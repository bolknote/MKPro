#include "mkpro/core/parser.hpp"
#include "mkpro/core/passes/hardware_domains.hpp"
#include "compilation_memo.hpp"
#include "mkpro/core/constant_folder.hpp"
#include "mkpro/core/emit/integer_power.hpp"
#include "mkpro/core/emit/lowering_helpers.hpp"
#include "mkpro/core/emit/lowering/expr.hpp"
#include "mkpro/core/expression_operators.hpp"
#include "mkpro/core/integer_bounds.hpp"
#include "mkpro/core/reaching_values.hpp"
#include "mkpro/core/prompt.hpp"
#include "mkpro/core/rule_cfg.hpp"
#include "mkpro/core/state_banks.hpp"
#include "mkpro/core/statement_expressions.hpp"
#include "mkpro/core/v2_const.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <regex>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <unordered_set>
#include <utility>

namespace mkpro {

namespace {

struct SourceLine {
  std::string text;
  int line = 0;
};

const std::unordered_set<std::string> kReservedRuleNames = {
    "board",   "break",   "continue", "else",   "expected_mode", "expected_mode_only", "fn",
    "for",     "halt",    "if",       "loop",   "match",         "otherwise",          "pause",
    "preview", "program", "read",     "return", "state",
};

std::string trim(std::string value) {
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())) != 0) {
    value.erase(value.begin());
  }
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())) != 0) {
    value.pop_back();
  }
  return value;
}

bool starts_with(std::string_view value, std::string_view prefix) {
  return value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix;
}

bool ends_with(std::string_view value, std::string_view suffix) {
  return value.size() >= suffix.size() && value.substr(value.size() - suffix.size()) == suffix;
}

bool starts_setup_value_set(std::string_view prefix) {
  if (!ends_with(prefix, "in") || prefix.find("stack.") == std::string_view::npos)
    return false;
  static const std::regex inline_prefix(
      R"(^[A-Za-z_][A-Za-z0-9_]*\s*:[^=]*=\s*stack\.[A-Za-z_][A-Za-z0-9_]*\s+in$)");
  return std::regex_match(prefix.begin(), prefix.end(), inline_prefix);
}

std::string strip_comment(const std::string& text) {
  bool quoted = false;
  bool escaped = false;
  for (std::size_t index = 0; index < text.size(); ++index) {
    const char ch = text.at(index);
    if (escaped) {
      escaped = false;
      continue;
    }
    if (quoted && ch == '\\') {
      escaped = true;
      continue;
    }
    if (ch == '"') {
      quoted = !quoted;
      continue;
    }
    if (!quoted && ch == '#')
      return text.substr(0, index);
    if (!quoted && ch == '/' && index + 1 < text.size() && text.at(index + 1) == '/') {
      return text.substr(0, index);
    }
  }
  return text;
}

std::vector<std::string> tokenize_inline_grammar(const std::string& text,
                                                 bool* open_setup_value_set = nullptr) {
  std::vector<std::string> tokens;
  std::string token;
  int paren_depth = 0;
  int bracket_depth = 0;
  bool quoted = false;
  bool escaped = false;
  bool setup_value_set = false;

  for (char ch : text) {
    if (setup_value_set) {
      token.push_back(ch);
      if (ch == '}')
        setup_value_set = false;
      continue;
    }
    if (escaped) {
      token.push_back(ch);
      escaped = false;
      continue;
    }
    if (quoted) {
      token.push_back(ch);
      if (ch == '\\')
        escaped = true;
      else if (ch == '"')
        quoted = false;
      continue;
    }
    if (ch == '"') {
      quoted = true;
      token.push_back(ch);
      continue;
    }
    if (ch == '(') {
      ++paren_depth;
      token.push_back(ch);
      continue;
    }
    if (ch == ')' && paren_depth > 0) {
      --paren_depth;
      token.push_back(ch);
      continue;
    }
    if (ch == '[') {
      ++bracket_depth;
      token.push_back(ch);
      continue;
    }
    if (ch == ']' && bracket_depth > 0) {
      --bracket_depth;
      token.push_back(ch);
      continue;
    }
    if (ch == ';' && paren_depth == 0 && bracket_depth == 0) {
      const std::string trimmed = trim(token);
      if (!trimmed.empty())
        tokens.push_back(trimmed);
      token.clear();
      continue;
    }
    // Braces in the documented raw mnemonics F x^{2} and F x^{y}
    // belong to the instruction, even before the raw block is parsed.
    if (ch == '{' && paren_depth == 0 && bracket_depth == 0 &&
        (starts_setup_value_set(trim(token)) || trim(token) == "F x^")) {
      token.push_back(ch);
      setup_value_set = true;
      continue;
    }
    if ((ch == '{' || ch == '}') && paren_depth == 0 && bracket_depth == 0) {
      const std::string trimmed = trim(token);
      if (!trimmed.empty())
        tokens.push_back(trimmed);
      token.clear();
      tokens.emplace_back(1, ch);
      continue;
    }
    token.push_back(ch);
  }

  const std::string trimmed = trim(token);
  if (!trimmed.empty())
    tokens.push_back(trimmed);
  if (open_setup_value_set != nullptr)
    *open_setup_value_set = setup_value_set;
  return tokens;
}

bool has_open_setup_value_set(const std::string& text) {
  const std::size_t brace = text.rfind('{');
  if (brace == std::string::npos || text.find('}', brace) != std::string::npos ||
      text.find("stack.") == std::string::npos) {
    return false;
  }
  // Use the same token boundaries as the parser, including after an inline block opener.
  bool open = false;
  (void)tokenize_inline_grammar(text, &open);
  return open;
}

std::vector<std::string> tokenize_inline_blocks(const std::string& text) {
  const std::vector<std::string> raw_tokens = tokenize_inline_grammar(text);
  std::vector<std::string> lines;
  std::string pending;

  for (const auto& token : raw_tokens) {
    if (token == "{") {
      if (!trim(pending).empty())
        lines.push_back(trim(pending) + " {");
      else
        lines.push_back("{");
      pending.clear();
      continue;
    }
    if (token == "}") {
      const std::string body = trim(pending);
      if (!body.empty())
        lines.push_back(body);
      lines.push_back("}");
      pending.clear();
      continue;
    }
    if (!pending.empty())
      pending.push_back(' ');
    pending += token;
  }
  if (!trim(pending).empty())
    lines.push_back(trim(pending));
  return lines;
}

std::vector<SourceLine> normalize_source_line(const std::string& text, int line) {
  const std::string stripped = trim(strip_comment(text));
  if (stripped.empty())
    return {};
  std::vector<SourceLine> result;
  for (const auto& line_text : tokenize_inline_blocks(stripped)) {
    result.push_back(SourceLine{.text = line_text, .line = line});
  }
  return result;
}

void update_expression_nesting(const std::string& text, int& paren_depth, int& bracket_depth) {
  bool quoted = false;
  bool escaped = false;
  for (const char ch : text) {
    if (escaped) {
      escaped = false;
      continue;
    }
    if (quoted && ch == '\\') {
      escaped = true;
      continue;
    }
    if (ch == '"') {
      quoted = !quoted;
      continue;
    }
    if (quoted)
      continue;
    if (ch == '(')
      ++paren_depth;
    else if (ch == ')' && paren_depth > 0)
      --paren_depth;
    else if (ch == '[')
      ++bracket_depth;
    else if (ch == ']' && bracket_depth > 0)
      --bracket_depth;
  }
}

bool ends_with_expression_continuation(const std::string& text) {
  const std::string value = trim(text);
  if (value.empty())
    return false;

  // Raw code may use an arithmetic mnemonic as a complete physical line.
  static const std::regex addressed_raw_operator(R"(^[0-9A-Fa-f]{2}:\s*[+*/-]\s*$)");
  if (value == "+" || value == "-" || value == "*" || value == "/" ||
      std::regex_match(value, addressed_raw_operator)) {
    return false;
  }
  if (ends_with(value, "++") || ends_with(value, "--"))
    return false;

  const char last = value.back();
  if (last == ',' || last == '=' || last == '<' || last == '>' || last == '!' || last == '+' ||
      last == '-' || last == '*' || last == '/' || last == '%' || last == '^') {
    return true;
  }
  return ends_with(value, " in") || ends_with(value, "\tin") || ends_with(value, "&&") ||
         ends_with(value, "||");
}

std::vector<SourceLine> normalize_source(const std::string& source) {
  std::vector<SourceLine> result;
  std::istringstream input(source);
  std::string line;
  std::string pending;
  int pending_line = 0;
  int paren_depth = 0;
  int bracket_depth = 0;

  auto flush_pending = [&]() {
    auto lines = normalize_source_line(pending, pending_line);
    result.insert(result.end(), lines.begin(), lines.end());
    pending.clear();
    pending_line = 0;
    paren_depth = 0;
    bracket_depth = 0;
  };

  int line_number = 1;
  while (std::getline(input, line)) {
    const std::string stripped = trim(strip_comment(line));
    if (!stripped.empty()) {
      if (pending.empty())
        pending_line = line_number;
      else
        pending.push_back(' ');
      pending += stripped;
      update_expression_nesting(stripped, paren_depth, bracket_depth);
      if (paren_depth == 0 && bracket_depth == 0 &&
          !has_open_setup_value_set(pending) && !ends_with_expression_continuation(stripped)) {
        flush_pending();
      }
    }
    ++line_number;
  }
  if (!pending.empty())
    flush_pending();
  return result;
}

std::vector<std::string> split_top_level(const std::string& text, std::string_view separator) {
  std::vector<std::string> args;
  std::size_t start = 0;
  int depth = 0;
  int bracket_depth = 0;
  bool quote = false;
  bool escaped = false;
  for (std::size_t index = 0; index < text.size(); ++index) {
    const char ch = text.at(index);
    if (quote) {
      if (escaped)
        escaped = false;
      else if (ch == '\\')
        escaped = true;
      else if (ch == '"')
        quote = false;
      continue;
    }
    if (ch == '"') {
      quote = true;
      continue;
    }
    if (ch == '(')
      ++depth;
    else if (ch == ')' && depth > 0)
      --depth;
    else if (ch == '[')
      ++bracket_depth;
    else if (ch == ']' && bracket_depth > 0)
      --bracket_depth;
    else if (depth == 0 && bracket_depth == 0 &&
             text.compare(index, separator.size(), separator) == 0) {
      args.push_back(trim(text.substr(start, index - start)));
      index += separator.size() - 1;
      start = index + 1;
    }
  }
  args.push_back(trim(text.substr(start)));
  return args;
}

std::vector<std::string> split_args(const std::string& text, int line) {
  if (trim(text).empty())
    return {};
  auto args = split_top_level(text, ",");
  if (std::ranges::find(args, "") != args.end())
    throw ParseError("Empty item in comma-separated list", line);
  return args;
}

bool is_identifier_start(unsigned char ch) {
  return std::isalpha(ch) != 0 || ch == '_' || ch >= 0x80;
}

bool is_identifier_continue(unsigned char ch) {
  return std::isalnum(ch) != 0 || ch == '_' || ch >= 0x80;
}

bool is_identifier_text(const std::string& text) {
  if (text.empty() || !is_identifier_start(static_cast<unsigned char>(text.front())))
    return false;
  return std::all_of(text.begin() + 1, text.end(), [](char ch) {
    return is_identifier_continue(static_cast<unsigned char>(ch));
  });
}

bool is_numeric_literal_text(const std::string& text) {
  static const std::regex pattern(R"(^-?\d+(?:\.\d+)?(?:e[+-]?\d+)?$)", std::regex::icase);
  return std::regex_match(trim(text), pattern);
}

bool is_machine_numeric_literal_continue(unsigned char ch) {
  return std::isdigit(ch) != 0 || ch == '_' || (ch >= 'A' && ch <= 'F') ||
         (ch >= 'a' && ch <= 'f');
}

bool is_machine_numeric_literal_text(const std::string& text) {
  const std::string value = trim(text);
  if (value.empty())
    return false;
  std::size_t index = value.front() == '-' ? 1U : 0U;
  if (index >= value.size() || std::isdigit(static_cast<unsigned char>(value.at(index))) == 0)
    return false;

  bool saw_machine_digit = false;
  for (; index < value.size(); ++index) {
    const unsigned char ch = static_cast<unsigned char>(value.at(index));
    if (!is_machine_numeric_literal_continue(ch) && ch != '.')
      return false;
    saw_machine_digit =
        saw_machine_digit || ch == '_' || (ch >= 'A' && ch <= 'F') || (ch >= 'a' && ch <= 'f');
  }
  return saw_machine_digit;
}

std::optional<std::pair<std::string, std::string>> parse_call(const std::string& text) {
  std::size_t index = 0;
  while (index < text.size() && std::isspace(static_cast<unsigned char>(text.at(index))) != 0) {
    ++index;
  }
  const std::size_t name_start = index;
  if (index >= text.size() || !is_identifier_start(static_cast<unsigned char>(text.at(index)))) {
    return std::nullopt;
  }
  while (index < text.size() &&
         is_identifier_continue(static_cast<unsigned char>(text.at(index)))) {
    ++index;
  }
  const std::string name = text.substr(name_start, index - name_start);
  while (index < text.size() && std::isspace(static_cast<unsigned char>(text.at(index))) != 0) {
    ++index;
  }
  if (index >= text.size() || text.at(index) != '(')
    return std::nullopt;
  const std::size_t open = index;
  int depth = 0;
  bool quote = false;
  bool escaped = false;
  for (; index < text.size(); ++index) {
    const char ch = text.at(index);
    if (quote) {
      if (escaped)
        escaped = false;
      else if (ch == '\\')
        escaped = true;
      else if (ch == '"')
        quote = false;
      continue;
    }
    if (ch == '"') {
      quote = true;
      continue;
    }
    if (ch == '(') {
      ++depth;
      continue;
    }
    if (ch != ')')
      continue;
    --depth;
    if (depth == 0) {
      if (!trim(text.substr(index + 1)).empty())
        return std::nullopt;
      return std::pair{name, text.substr(open + 1, index - open - 1)};
    }
    if (depth < 0)
      return std::nullopt;
  }
  return std::nullopt;
}

std::optional<std::pair<std::string, std::string>> parse_named_call(const std::string& text,
                                                                    const std::string& name) {
  auto call = parse_call(text);
  if (!call.has_value() || call->first != name)
    return std::nullopt;
  return call;
}

std::string parse_quoted_text(const std::string& text, int line, std::string_view context) {
  if (text.size() < 2 || text.front() != '"' || text.back() != '"') {
    throw ParseError("Invalid " + std::string(context) + " string literal '" + text + "'", line);
  }
  std::string result;
  bool escaped = false;
  for (std::size_t index = 1; index + 1 < text.size(); ++index) {
    const char ch = text.at(index);
    if (escaped) {
      switch (ch) {
      case '"':
      case '\\':
        result.push_back(ch);
        break;
      case 'n':
        result.push_back('\n');
        break;
      case 'r':
        result.push_back('\r');
        break;
      case 't':
        result.push_back('\t');
        break;
      default:
        result.push_back(ch);
        break;
      }
      escaped = false;
      continue;
    }
    if (ch == '\\') {
      escaped = true;
      continue;
    }
    result.push_back(ch);
  }
  if (escaped)
    throw ParseError("Invalid " + std::string(context) + " string literal '" + text + "'", line);
  return result;
}

std::vector<std::string> parse_comma_identifier_list(const std::string& text, int line) {
  const std::string trimmed = trim(text);
  if (trimmed.empty())
    return {};
  std::vector<std::string> params;
  std::size_t start = 0;
  for (std::size_t index = 0; index <= text.size(); ++index) {
    if (index != text.size() && text.at(index) != ',')
      continue;
    std::string part = trim(text.substr(start, index - start));
    if (part.empty())
      throw ParseError("Function parameters must be comma-separated identifiers", line);
    params.push_back(std::move(part));
    start = index + 1;
  }
  return params;
}

std::vector<std::string> tokenize_expression(const std::string& source, int line) {
  std::vector<std::string> tokens;
  std::size_t index = 0;
  while (index < source.size()) {
    while (index < source.size() &&
           std::isspace(static_cast<unsigned char>(source.at(index))) != 0) {
      ++index;
    }
    if (index >= source.size())
      break;
    const char ch = source.at(index);
    if (ch == '"') {
      const std::size_t start = index++;
      bool escaped = false;
      bool closed = false;
      while (index < source.size()) {
        const char current = source.at(index++);
        if (escaped) {
          escaped = false;
        } else if (current == '\\') {
          escaped = true;
        } else if (current == '"') {
          closed = true;
          break;
        }
      }
      if (!closed)
        throw ParseError("Unclosed expression string literal", line);
      tokens.push_back(source.substr(start, index - start));
      continue;
    }
    const unsigned char uch = static_cast<unsigned char>(ch);
    if (is_identifier_start(uch)) {
      const std::size_t start = index++;
      while (index < source.size() &&
             is_identifier_continue(static_cast<unsigned char>(source.at(index)))) {
        ++index;
      }
      tokens.push_back(source.substr(start, index - start));
      continue;
    }
    if (std::isdigit(uch) != 0) {
      const std::size_t start = index++;
      while (index < source.size() &&
             std::isdigit(static_cast<unsigned char>(source.at(index))) != 0) {
        ++index;
      }
      if (index < source.size() && source.at(index) == '.' && source.compare(index, 2, "..") != 0) {
        ++index;
        while (index < source.size() &&
               std::isdigit(static_cast<unsigned char>(source.at(index))) != 0) {
          ++index;
        }
      }
      const std::size_t exponent = index;
      int order = 0;
      if (index < source.size() && (source.at(index) == 'e' || source.at(index) == 'E')) {
        ++index;
        if (index < source.size() && (source.at(index) == '+' || source.at(index) == '-'))
          ++index;
        const std::size_t digits = index;
        while (index < source.size() &&
               std::isdigit(static_cast<unsigned char>(source.at(index))) != 0) {
          ++index;
        }
        if (digits == index) {
          index = exponent;
        } else {
          const auto parsed = std::from_chars(source.data() + digits, source.data() + index, order);
          if (parsed.ec != std::errc{} || order > 99)
            throw ParseError("Number exponent is out of range: " +
                                 source.substr(start, index - start), line);
          if (source[exponent + 1] == '-')
            order = -order;
        }
      }
      // The normalized order must fit the hardware even without a ВП suffix.
      const auto mantissa = std::string_view(source).substr(start, exponent - start);
      const auto first = mantissa.find_first_not_of("0.");
      const auto point = std::min(mantissa.find('.'), mantissa.size());
      const auto shift = first == std::string_view::npos ? 0LL :
          static_cast<long long>(point) - static_cast<long long>(first) - (first < point);
      if (shift + order < -99 || shift + order > 99)
        throw ParseError("Number exponent is out of range: " +
                             source.substr(start, index - start), line);
      while (index < source.size() &&
             is_machine_numeric_literal_continue(static_cast<unsigned char>(source.at(index)))) {
        ++index;
      }
      tokens.push_back(source.substr(start, index - start));
      continue;
    }
    if (index + 1 < source.size()) {
      const std::string two = source.substr(index, 2);
      if (is_comparison_operator(two) || two == "**" || two == ".." || two == "&&" || two == "||") {
        tokens.push_back(two);
        index += 2;
        continue;
      }
    }
    if (std::string("()[].+-*/%^,<>!").find(ch) != std::string::npos) {
      tokens.emplace_back(1, ch);
      ++index;
      continue;
    }
    throw ParseError("Cannot tokenize expression near '" + source.substr(index) + "'", line);
  }
  return tokens;
}

std::string lower_ascii_text(std::string value);

bool builtin_name(const std::string& name) {
  return core::emit::calculator_builtin_arity(name) || name == "random" || name == "entered" ||
         name == "sum" || core::emit::is_grid_norm_name(name) ||
         core::emit::is_small_set_macro_name(name) || name == "cell_at" ||
         name == "contains" || name == "has";
}

int random_bound(const Expression& bound, int line) {
  const bool negative = bound.kind == "unary" && bound.op == "-";
  const auto& literal = negative ? *bound.expr : bound;
  const auto& raw = literal.raw;
  int value = 0;
  const auto end = raw.data() + raw.size();
  const auto parsed = std::from_chars(raw.data(), end, value);
  if (literal.kind != "number" || parsed.ec != std::errc{} || parsed.ptr != end ||
      value > 99'999'999)
    throw ParseError("random(first..last) requires integer literals of at most eight digits", line);
  return negative ? -value : value;
}

Expression integer_random_draw(const Expression& first, const Expression& last, int line) {
  const int low = random_bound(first, line);
  const int high = random_bound(last, line);
  if (low > high)
    throw ParseError("random(first..last) requires first <= last", line);
  const int width = high - low + 1;
  if (width > 100'000'000)
    throw ParseError("random(first..last) spans more than 100000000 integers", line);

  // Use the existing int(random(...)) lowering in both programs. It avoids
  // К [x], which can freeze the MK-61 RNG. Shift after truncating so that
  // negative ranges work too. A singleton still consumes one draw.
  Expression draw{.kind = "call", .callee = "random"};
  if (width != 1)
    draw.args.push_back(Expression{.kind = "number", .raw = std::to_string(width)});
  Expression integer{.kind = "call", .callee = "int", .args = {std::move(draw)}};
  if (low == 0)
    return integer;
  Expression offset{.kind = "number", .raw = std::to_string(low < 0 ? -low : low)};
  return Expression{.kind = "binary",
                    .op = low < 0 ? "-" : "+",
                    .left = std::make_shared<Expression>(std::move(integer)),
                    .right = std::make_shared<Expression>(std::move(offset))};
}

class ExpressionParser {
public:
  ExpressionParser(std::string source, int line)
      : source_(std::move(source)), line_(line), tokens_(tokenize_expression(source_, line_)) {}

  Expression parse() {
    Expression expr = parse_value();
    if (!done()) {
      throw ParseError("Unexpected token '" + peek() + "' in expression '" + source_ + "'", line_);
    }
    return expr;
  }

private:
  Expression parse_value() {
    return parse_logical("||");
  }

  Expression parse_logical(std::string_view op) {
    const auto operand = [&] { return op == "||" ? parse_logical("&&") : parse_comparison(); };
    auto left = operand();
    while (peek_optional() == op) {
      (void)next();
      left = Expression{.kind = "binary",
                        .op = std::string(op),
                        .left = std::make_shared<Expression>(std::move(left)),
                        .right = std::make_shared<Expression>(operand())};
    }
    return left;
  }

  Expression parse_comparison() {
    const auto first = index_;
    auto left = parse_additive();
    if (!is_comparison_operator(peek_optional()) && peek_optional() != "in")
      return left;
    const auto op = next();
    auto right = parse_additive();
    if (op == "in" && right.kind != "identifier")
      throw ParseError("Expected a collection name after 'in'", line_);
    if (is_comparison_operator(peek_optional()) || peek_optional() == "in")
      throw ParseError("Use '&&' or parentheses between comparisons", line_);
    // Keep !x in cells as a negated membership test. An explicit (!x)
    // instead supplies the numeric index, just as it does in arithmetic.
    Expression* operand = &left;
    if (op == "in")
      for (auto i = first; tokens_[i] == "!" && operand->op == "!"; ++i)
        operand = operand->expr.get();
    *operand = Expression{.kind = "binary",
                          .op = op,
                          .left = std::make_shared<Expression>(std::move(*operand)),
                          .right = std::make_shared<Expression>(std::move(right))};
    return left;
  }

  Expression parse_additive() {
    Expression left = parse_multiplicative();
    while (peek_optional() == "+" || peek_optional() == "-") {
      const std::string op = next();
      Expression result;
      result.kind = "binary";
      result.op = op;
      result.left = std::make_shared<Expression>(std::move(left));
      result.right = std::make_shared<Expression>(parse_multiplicative());
      left = std::move(result);
    }
    return left;
  }

  Expression parse_multiplicative() {
    Expression left = parse_unary();
    while (peek_optional() == "*" || peek_optional() == "/" || peek_optional() == "%") {
      const std::string op = next();
      Expression result;
      result.kind = "binary";
      result.op = op;
      result.left = std::make_shared<Expression>(std::move(left));
      result.right = std::make_shared<Expression>(parse_unary());
      left = std::move(result);
    }
    return left;
  }

  Expression parse_unary() {
    if (peek_optional() == "-" || peek_optional() == "!") {
      Expression result;
      result.kind = "unary";
      result.op = next();
      result.expr = std::make_shared<Expression>(parse_unary());
      return result;
    }
    Expression base = parse_primary();
    if (peek_optional() != "^" && peek_optional() != "**")
      return base;
    // The exponent can itself be signed or another power. Keep the existing
    // pow() representation so both spellings share folding and code generation.
    (void)next();
    Expression power;
    power.kind = "call";
    power.callee = "pow";
    power.args.push_back(std::move(base));
    power.args.push_back(parse_unary());
    return power;
  }

  Expression parse_primary() {
    const std::string token = next();
    if (token == "(") {
      Expression expr = parse_value();
      expect(")");
      return expr;
    }
    if (starts_with(token, "\"")) {
      Expression expr;
      expr.kind = "string";
      expr.text = parse_quoted_text(token, line_, "expression");
      return expr;
    }
    if ((is_numeric_literal_text(token) || is_machine_numeric_literal_text(token)) &&
        token.front() != '-') {
      Expression expr;
      expr.kind = "number";
      expr.raw = token;
      return expr;
    }
    if (is_identifier_text(token)) {
      if (peek_optional() == "(") {
        (void)next();
        Expression expr;
        expr.kind = "call";
        // Explicit calls to shadowing functions have already been bound.
        // Canonicalize builtins before effect, range and arity analysis.
        const auto lower = lower_ascii_text(token);
        expr.callee = lower != token && builtin_name(lower) ? lower : token;
        if (peek_optional() != ")") {
          do {
            expr.args.push_back(parse_value());
            if (peek_optional() == ".." && expr.args.size() == 1 &&
                expr.callee == "random") {
              (void)next();
              const auto last = parse_additive();
              expect(")");
              return integer_random_draw(expr.args.front(), last, line_);
            }
            if (peek_optional() != ",")
              break;
            (void)next();
          } while (!done());
        }
        expect(")");
        return expr;
      }
      if (peek_optional() == "[") {
        (void)next();
        auto index = std::make_shared<Expression>(parse_value());
        expect("]");
        Expression expr;
        expr.kind = "indexed";
        expr.base = token;
        expr.index = std::move(index);
        if (peek_optional() == ".") {
          (void)next();
          const std::string member = next();
          if (!is_identifier_text(member)) {
            throw ParseError("Expected indexed field name, got '" + member + "' in expression '" +
                                 source_ + "'",
                             line_);
          }
          expr.field = member;
        }
        return expr;
      }
      Expression expr;
      expr.kind = "identifier";
      expr.name = token;
      return expr;
    }
    throw ParseError("Unexpected token '" + token + "' in expression '" + source_ + "'", line_);
  }

  void expect(const std::string& token) {
    const std::string actual = next();
    if (actual != token) {
      throw ParseError(
          "Expected '" + token + "', got '" + actual + "' in expression '" + source_ + "'", line_);
    }
  }

  [[nodiscard]] bool done() const {
    return index_ >= tokens_.size();
  }

  std::string peek() const {
    if (done())
      throw ParseError("Unexpected end of expression '" + source_ + "'", line_);
    return tokens_.at(index_);
  }

  std::string peek_optional() const {
    return done() ? std::string{} : tokens_.at(index_);
  }

  std::string next() {
    const std::string token = peek();
    ++index_;
    return token;
  }

  std::string source_;
  int line_;
  std::vector<std::string> tokens_;
  std::size_t index_ = 0;
};

struct DisplayToken {
  std::string kind;
  std::string text;
};

std::vector<DisplayToken> tokenize_display_items(const std::string& text, int line) {
  std::vector<DisplayToken> tokens;
  std::size_t index = 0;
  while (index < text.size()) {
    const char ch = text.at(index);
    if (std::isspace(static_cast<unsigned char>(ch)) != 0) {
      ++index;
      continue;
    }
    if (ch == ',') {
      tokens.push_back(DisplayToken{.kind = "comma"});
      ++index;
      continue;
    }
    if (ch == '"') {
      const std::size_t start = index++;
      bool escaped = false;
      bool closed = false;
      while (index < text.size()) {
        const char current = text.at(index++);
        if (escaped)
          escaped = false;
        else if (current == '\\')
          escaped = true;
        else if (current == '"') {
          closed = true;
          break;
        }
      }
      if (!closed)
        throw ParseError("Unclosed display string literal", line);
      tokens.push_back(DisplayToken{.kind = "item", .text = text.substr(start, index - start)});
      continue;
    }
    const std::size_t start = index;
    int depth = 0;
    while (index < text.size()) {
      const char current = text.at(index);
      if (current == '(')
        ++depth;
      else if (current == ')' && depth > 0)
        --depth;
      else if (current == ',' && depth == 0)
        break;
      ++index;
    }
    tokens.push_back(DisplayToken{.kind = "item", .text = trim(text.substr(start, index - start))});
  }
  return tokens;
}

DisplayItem parse_display_item(const std::string& text, int line) {
  const std::string trimmed = trim(text);
  if (starts_with(trimmed, "\"")) {
    return DisplayItem{
        .kind = "literal",
        .text = parse_quoted_text(trimmed, line, "display"),
        .line = line,
    };
  }
  if (std::regex_match(trimmed, std::regex(R"(^\d+$)"))) {
    return DisplayItem{.kind = "literal", .text = trimmed, .line = line};
  }

  if (trimmed.find('"') != std::string::npos)
    throw ParseError("Display fragments must be separated by commas", line);

  DisplayItem item{.kind = "source", .name = trimmed, .line = line};
  if (const auto colon = trimmed.rfind(':'); colon != std::string::npos) {
    const auto width = trim(trimmed.substr(colon + 1));
    if ((width.size() != 1 && (width.size() != 2 || width.front() != '0')) || width.back() < '1' ||
        width.back() > '8')
      throw ParseError("Display width must be 1..8 or 01..08, got '" + width + "'", line);
    item.name = trim(trimmed.substr(0, colon));
    item.width = width.back() - '0';
    item.pad = width.size() == 2 ? "zero" : "space";
  }
  if (!is_identifier_text(item.name)) {
    auto expression = parse_expression(item.name, line);
    if (expression.kind == "identifier")
      item.name = expression.name;
    else
      item.expr = std::move(expression);
  }
  return item;
}

std::vector<DisplayItem> parse_display_item_list(const std::string& text, int line) {
  const auto tokens = tokenize_display_items(text, line);
  std::vector<DisplayItem> items;
  bool pending_comma = false;
  bool just_read_item = false;
  for (const auto& token : tokens) {
    if (token.kind == "comma") {
      if (!just_read_item || pending_comma) {
        throw ParseError("Display comma must separate two fragments", line);
      }
      pending_comma = true;
      just_read_item = false;
      continue;
    }
    DisplayItem item = parse_display_item(token.text, line);
    if (pending_comma) {
      pending_comma = false;
    } else if (just_read_item) {
      throw ParseError("Display fragments must be separated by commas", line);
    }
    if (!items.empty() && items.back().kind == "literal" && item.kind == "literal") {
      items.back().text += item.text;
    } else {
      items.push_back(std::move(item));
    }
    just_read_item = true;
  }
  if (pending_comma)
    throw ParseError("Display comma must separate two fragments", line);
  // Normalize glyphs before choosing between decimal, video and preloaded
  // forms. ASCII E in a preload is reserved for the numeric exponent.
  bool point = false;
  for (auto& item : items) {
    if (item.kind != "literal")
      continue;
    auto& glyphs = item.text;
    // The radix point belongs to the preceding cell. Give a leading point
    // an explicit units column before any numeric display shortcuts run.
    if (&item == &items.front()) {
      const auto first = glyphs.find_first_not_of(' ');
      if (first != std::string::npos && (glyphs[first] == '.' || glyphs[first] == ','))
        glyphs.insert(first, 1, '0');
    }
    for (const char ch : glyphs) {
      if (ch != '.' && ch != ',')
        continue;
      if (point)
        throw ParseError("A display can have only one decimal point", line);
      point = true;
    }
    std::replace(glyphs.begin(), glyphs.end(), 'O', '0');
    for (auto i = glyphs.find("О"); i != std::string::npos; i = glyphs.find("О", i + 1))
      glyphs.replace(i, sizeof("О") - 1, "0");
    for (auto i = glyphs.find('E'); i != std::string::npos; i = glyphs.find('E', i + 2))
      glyphs.replace(i, 1, "Е");
  }
  return items;
}

std::optional<std::size_t> find_assignment_equal(const std::string& text) {
  bool quoted = false;
  int depth = 0;
  for (std::size_t index = 0; index < text.size(); ++index) {
    const char ch = text[index];
    if (quoted && ch == '\\') {
      ++index;
      continue;
    }
    if (ch == '"')
      quoted = !quoted;
    if (quoted)
      continue;
    if (ch == '(' || ch == '[')
      ++depth;
    if (ch == ')' || ch == ']')
      --depth;
    if (depth != 0 || ch != '=')
      continue;
    const char prev = index == 0 ? '\0' : text.at(index - 1);
    const char next = index + 1 < text.size() ? text.at(index + 1) : '\0';
    if (prev == '!' || prev == '<' || prev == '>' || prev == '=' || next == '=')
      continue;
    return index;
  }
  return std::nullopt;
}

// A condition tests a bare number against zero. An assignment must instead
// keep the value of expressions such as (x < y) * 8, even inside extra parens.
std::optional<V2Statement> parse_condition(const std::string& text, int line,
                                           bool allow_implicit_test = true) {
  if (text.empty())
    throw ParseError("Expected a condition", line);
  std::vector<std::size_t> conjunctions;
  std::vector<std::size_t> disjunctions;
  std::vector<std::pair<std::size_t, std::string_view>> comparisons;
  std::size_t first_close = std::string::npos;
  std::string delimiters;
  bool quoted = false;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char ch = text[i];
    if (quoted && ch == '\\') {
      ++i;
    } else if (ch == '"') {
      quoted = !quoted;
    } else if (!quoted) {
      if (ch == '(' || ch == '[') {
        delimiters.push_back(ch == '(' ? ')' : ']');
      } else if (ch == ')' || ch == ']') {
        if (delimiters.empty() || delimiters.back() != ch)
          throw ParseError("Unexpected closing delimiter in condition", line);
        delimiters.pop_back();
        if (delimiters.empty() && first_close == std::string::npos)
          first_close = i;
      } else if (delimiters.empty() && (ch == '&' || ch == '|')) {
        if (i + 1 == text.size() || text[i + 1] != ch)
          throw ParseError("Use '&&' or '||' between conditions", line);
        (ch == '&' ? conjunctions : disjunctions).push_back(i);
        ++i;
      } else if (delimiters.empty()) {
        const auto token = std::string_view(text).substr(i, 2);
        if (is_comparison_operator(token) ||
            (token == "in" && i > 0 && i + 2 < text.size() &&
             std::isspace(static_cast<unsigned char>(text[i - 1])) &&
             std::isspace(static_cast<unsigned char>(text[i + 2])))) {
          comparisons.emplace_back(i, token);
          i += token.size() - 1;
        } else if (ch == '<' || ch == '>') {
          comparisons.emplace_back(i, token.substr(0, 1));
        }
      }
    }
  }
  if (!delimiters.empty() || quoted)
    throw ParseError("Unclosed delimiter in condition", line);

  V2Statement node{.kind = "v2_condition", .line = line};
  const auto& splits = disjunctions.empty() ? conjunctions : disjunctions;
  if (!splits.empty()) {
    node.op = disjunctions.empty() ? "&&" : "||";
    std::size_t start = 0;
    for (const auto split : splits) {
      node.body.push_back(parse_condition(trim(text.substr(start, split - start)), line).value());
      start = split + 2;
    }
    node.body.push_back(parse_condition(trim(text.substr(start)), line).value());
    return node;
  }
  std::size_t start = 0;
  while (start < text.size() && text[start] == '!' && text.compare(start, 2, "!=") != 0) {
    node.negated = !node.negated;
    start = text.find_first_not_of(" \t", start + 1);
    if (start == std::string::npos)
      throw ParseError("Expected a condition after '!'", line);
  }
  // Only peel negation here when it covers the entire test. For !x + y
  // or !x == y the expression parser must evaluate !x as a numeric operand.
  if (start != 0) {
    const auto end = comparisons.empty() ? text.size() : comparisons.front().first;
    if ((!comparisons.empty() && comparisons.front().second != "in") ||
        parse_expression(text.substr(0, end), line).op != "!") {
      start = 0;
      node.negated = false;
    }
  }
  if (text[start] == '(' && first_close == text.size() - 1) {
    auto group = parse_condition(trim(text.substr(start + 1, text.size() - start - 2)), line,
                                 allow_implicit_test || start != 0);
    if (group)
      group->negated = group->negated != node.negated;
    return group;
  }

  if (comparisons.empty()) {
    if (!allow_implicit_test && start == 0)
      return std::nullopt;
    node.predicate =
        V2Predicate{.kind = "v2_compare", .left = text.substr(start), .op = "!=", .right = "0"};
  } else {
    if (comparisons.size() != 1)
      throw ParseError("Use '&&' or parentheses between comparisons", line);
    const auto [pos, op] = comparisons.front();
    auto left = trim(text.substr(start, pos - start));
    auto right = trim(text.substr(pos + op.size()));
    if (op == "in") {
      if (!is_identifier_text(right))
        throw ParseError("Expected a collection name after 'in'", line);
      (void)parse_expression(left, line);
      node.predicate = V2Predicate{
          .kind = "v2_contains", .collection = std::move(right), .item = std::move(left)};
      return node;
    }
    node.predicate = V2Predicate{.kind = "v2_compare",
                                 .left = std::move(left),
                                 .op = std::string(op),
                                 .right = std::move(right)};
  }
  (void)parse_expression(node.predicate->left, line);
  (void)parse_expression(node.predicate->right, line);
  return node;
}

V2Statement conditional_statement(V2Statement condition, bool loop, bool negated) {
  const int line = condition.line;
  condition.negated = condition.negated != negated;
  // Retain the scalar AST, including the existing unless representation.
  if (condition.predicate && condition.body.empty() && !(loop && condition.negated)) {
    return V2Statement{.kind = loop ? "v2_while" : "v2_if",
                       .predicate = std::move(condition.predicate),
                       .negated = condition.negated,
                       .line = line};
  }
  V2Statement result{.kind = loop ? "v2_logical_while" : "v2_logical_if", .line = line};
  result.body.push_back(std::move(condition));
  return result;
}

std::string lower_v2_state_field_type(const std::string& type) {
  if (type == "counter")
    return "range";
  if (type == "coord" || type == "cells" || type == "coord_list")
    return "packed";
  return type;
}

StateFieldAst lower_v2_state_field(const V2StateField& field) {
  StateFieldAst lowered;
  lowered.name = field.name;
  lowered.type = lower_v2_state_field_type(field.type);
  lowered.min = field.min;
  lowered.max = field.max;
  lowered.initial_stack = field.initial_stack;
  lowered.implicit = field.implicit;
  lowered.line = field.line;
  if (field.initial.has_value()) {
    try {
      lowered.initial = ExpressionParser(*field.initial, field.line).parse();
    } catch (const ParseError&) {
      // V2 indexed/bulk initializers are lowered through setup-specific paths; the generic
      // state projection must not make otherwise valid V2 programs fail to parse.
    }
  }
  return lowered;
}

std::vector<StateAst> lower_v2_states(const V2Program& program) {
  if (program.state.empty())
    return {};
  StateAst state;
  state.name = program.name;
  state.line = program.line;
  state.fields.reserve(program.state.size());
  for (const V2StateField& field : program.state)
    state.fields.push_back(lower_v2_state_field(field));
  return {std::move(state)};
}

struct V2SpatialRewriteContext {
  const V2Program* program = nullptr;
  std::map<std::string, std::string> state_domains;
  std::map<std::string, std::pair<int, int>> state_ranges;
  std::map<std::string, std::string> world_encodings;
};

std::string lower_ascii_text(std::string value) {
  std::ranges::transform(value, value.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  return value;
}

std::optional<std::string> normalize_expected_mode_text(std::string value) {
  value = trim(std::move(value));
  if (value.empty())
    return std::nullopt;
  const std::string lower = lower_ascii_text(value);
  if (starts_with(lower, "r"))
    return "rad";
  if (starts_with(lower, "d"))
    return "deg";
  if (starts_with(lower, "g"))
    return "grd";
  if (starts_with(value, "Р") || starts_with(value, "р"))
    return "rad";
  if (starts_with(value, "ГР") || starts_with(value, "Гр") || starts_with(value, "гР") ||
      starts_with(value, "гр")) {
    return "grd";
  }
  if (starts_with(value, "Г") || starts_with(value, "г") || starts_with(value, "Д") ||
      starts_with(value, "д")) {
    return "deg";
  }
  return std::nullopt;
}

std::string decimal_ones_expression_text(const std::string& expr) {
  return "(" + expr + ") - 10 * int((" + expr + ") / 10)";
}

bool is_single_decimal_digit_expression(const std::string& expr,
                                        const V2SpatialRewriteContext& context) {
  const auto range = context.state_ranges.find(trim(expr));
  return range != context.state_ranges.end() && range->second.first >= 0 &&
         range->second.second <= 9;
}

std::optional<std::string> single_decimal_player_cells_field(
    const V2Program& program, const std::string& domain,
    const V2SpatialRewriteContext& context) {
  const auto world = context.world_encodings.find(domain);
  if (world == context.world_encodings.end() || world->second != "decimal_player")
    return std::nullopt;
  std::vector<std::string> names;
  for (const V2StateField& field : program.state) {
    if (field.type == "cells" && field.domain.has_value() && *field.domain == domain)
      names.push_back(field.name);
  }
  return names.size() == 1U ? std::optional<std::string>(names.front()) : std::nullopt;
}

std::string cell_map_name_for_domain(const std::string& domain,
                                     const V2SpatialRewriteContext& context) {
  const V2Program& program = *context.program;
  std::optional<std::string> explicit_map;
  std::optional<std::string> domain_specific;
  const std::string lower_domain = lower_ascii_text(domain);
  for (const V2StateField& field : program.state) {
    if (field.type != "packed")
      continue;
    const std::string lower_name = lower_ascii_text(field.name);
    if (!explicit_map.has_value() && (lower_name == "plan" || lower_name == "map"))
      explicit_map = field.name;
    if (!domain_specific.has_value() &&
        (lower_name == lower_domain + "_plan" || lower_name == lower_domain + "_map")) {
      domain_specific = field.name;
    }
  }
  if (domain_specific.has_value())
    return *domain_specific;
  if (explicit_map.has_value())
    return *explicit_map;
  if (const std::optional<std::string> cells =
          single_decimal_player_cells_field(program, domain, context)) {
    return *cells;
  }
  return "__cell_map_" + domain;
}

std::pair<std::optional<std::string>, std::optional<std::string>>
cell_at_domain_and_position(const std::vector<std::string>& args,
                            const V2SpatialRewriteContext& context) {
  if (args.size() == 2U)
    return {trim(args.at(0)), trim(args.at(1))};
  if (args.size() != 1U)
    return {std::nullopt, std::nullopt};
  const std::string pos = trim(args.front());
  const auto domain = context.state_domains.find(pos);
  if (domain == context.state_domains.end())
    return {std::nullopt, std::nullopt};
  return {domain->second, pos};
}

std::string cell_at_index_expression_text(const std::string& pos, const std::string& domain,
                                          const V2SpatialRewriteContext& context) {
  const auto world = context.world_encodings.find(domain);
  const std::string encoding = world == context.world_encodings.end() ? "" : world->second;
  if (encoding == "row_scan" || encoding == "floor_plan" || encoding == "decimal_player" ||
      encoding == "pier_to_ship") {
    if (is_single_decimal_digit_expression(pos, context))
      return pos;
    return decimal_ones_expression_text(pos);
  }
  return pos;
}

std::optional<std::string> cell_at_expression_text(const std::vector<std::string>& args,
                                                   const V2SpatialRewriteContext& context) {
  auto [domain, pos] = cell_at_domain_and_position(args, context);
  if (!domain.has_value() || !pos.has_value())
    return std::nullopt;
  return "digit_at(" + cell_map_name_for_domain(*domain, context) + ", " +
         cell_at_index_expression_text(*pos, *domain, context) + ")";
}

std::optional<std::pair<std::size_t, std::size_t>>
call_span_at(const std::string& text, std::size_t name_pos, const std::string& name) {
  if (name_pos > 0 &&
      is_identifier_continue(static_cast<unsigned char>(text.at(name_pos - 1)))) {
    return std::nullopt;
  }
  std::size_t index = name_pos + name.size();
  if (index < text.size() && is_identifier_continue(static_cast<unsigned char>(text.at(index))))
    return std::nullopt;
  while (index < text.size() && std::isspace(static_cast<unsigned char>(text.at(index))) != 0)
    ++index;
  if (index >= text.size() || text.at(index) != '(')
    return std::nullopt;

  const std::size_t open = index;
  int depth = 0;
  bool quote = false;
  bool escaped = false;
  for (; index < text.size(); ++index) {
    const char ch = text.at(index);
    if (quote) {
      if (escaped)
        escaped = false;
      else if (ch == '\\')
        escaped = true;
      else if (ch == '"')
        quote = false;
      continue;
    }
    if (ch == '"') {
      quote = true;
      continue;
    }
    if (ch == '(') {
      ++depth;
      continue;
    }
    if (ch != ')')
      continue;
    --depth;
    if (depth == 0)
      return std::pair{open, index};
    if (depth < 0)
      return std::nullopt;
  }
  return std::nullopt;
}

std::string rewrite_cell_at_calls(const std::string& text, const V2SpatialRewriteContext& context) {
  static const std::string name = "cell_at";
  std::string result;
  std::size_t search = 0;
  std::size_t copied = 0;
  while (true) {
    const std::size_t pos = text.find(name, search);
    if (pos == std::string::npos)
      break;
    const std::optional<std::pair<std::size_t, std::size_t>> span =
        call_span_at(text, pos, name);
    if (!span.has_value()) {
      search = pos + name.size();
      continue;
    }
    const std::string raw_args = text.substr(span->first + 1, span->second - span->first - 1);
    const std::optional<std::string> replacement =
        cell_at_expression_text(split_top_level(raw_args, ","), context);
    if (!replacement.has_value()) {
      search = span->second + 1;
      continue;
    }
    result.append(text.substr(copied, pos - copied));
    result.append(*replacement);
    copied = span->second + 1;
    search = copied;
  }
  if (copied == 0)
    return text;
  result.append(text.substr(copied));
  return result;
}

void rewrite_optional_expression_text(std::optional<std::string>& text,
                                      const V2SpatialRewriteContext& context) {
  if (text.has_value())
    *text = rewrite_cell_at_calls(*text, context);
}

void rewrite_display_items(std::vector<DisplayItem>& items,
                           const V2SpatialRewriteContext& context) {
  for (DisplayItem& item : items) {
    if (!item.expr.has_value())
      continue;
    item.name = rewrite_cell_at_calls(item.name, context);
    item.expr = parse_expression(item.name, item.line);
  }
}

void rewrite_statement_spatial_expressions(V2Statement& statement,
                                           const V2SpatialRewriteContext& context) {
  rewrite_optional_expression_text(statement.expr, context);
  if (statement.predicate.has_value()) {
    statement.predicate->left = rewrite_cell_at_calls(statement.predicate->left, context);
    statement.predicate->right = rewrite_cell_at_calls(statement.predicate->right, context);
    statement.predicate->item = rewrite_cell_at_calls(statement.predicate->item, context);
  }
  if (statement.items.has_value())
    rewrite_display_items(*statement.items, context);
  for (std::string& arg : statement.args)
    arg = rewrite_cell_at_calls(arg, context);
  for (V2RawInput& input : statement.inputs)
    input.expr = rewrite_cell_at_calls(input.expr, context);
  for (V2Statement& child : statement.body)
    rewrite_statement_spatial_expressions(child, context);
  for (V2Statement& child : statement.then_body)
    rewrite_statement_spatial_expressions(child, context);
  for (V2Statement& child : statement.else_body)
    rewrite_statement_spatial_expressions(child, context);
  for (V2MatchCase& match_case : statement.cases) {
    if (match_case.action != nullptr)
      rewrite_statement_spatial_expressions(*match_case.action, context);
  }
  if (statement.otherwise != nullptr)
    rewrite_statement_spatial_expressions(*statement.otherwise, context);
}

V2SpatialRewriteContext build_spatial_rewrite_context(const V2Program& program) {
  V2SpatialRewriteContext context;
  context.program = &program;
  for (const V2StateField& field : program.state) {
    if (field.domain.has_value())
      context.state_domains[field.name] = *field.domain;
    if (field.min.has_value() && field.max.has_value())
      context.state_ranges[field.name] = {*field.min, *field.max};
  }
  for (const V2World& world : program.worlds) {
    if (world.position.has_value() && world.position->encoding.has_value())
      context.world_encodings[world.name] = *world.position->encoding;
  }
  return context;
}

void rewrite_v2_spatial_expressions(V2Program& program) {
  const V2SpatialRewriteContext context = build_spatial_rewrite_context(program);
  for (V2Const& constant : program.consts)
    constant.expr = rewrite_cell_at_calls(constant.expr, context);
  for (V2StateField& field : program.state)
    rewrite_optional_expression_text(field.initial, context);
  for (V2Statement& statement : program.body)
    rewrite_statement_spatial_expressions(statement, context);
  for (V2Rule& rule : program.rules) {
    for (V2Statement& statement : rule.body)
      rewrite_statement_spatial_expressions(statement, context);
  }
}

using core::visit_statements;

using NamesByFunction = std::map<std::string, std::set<std::string>>;

void visit_field_initializers(const V2StateField& field, const auto& visit) {
  if (!field.initial)
    return;
  const auto& text = *field.initial;
  if (text.starts_with('[') && text.ends_with(']')) {
    for (const auto& item : split_args(text.substr(1, text.size() - 2), field.line))
      visit(item);
  } else {
    visit(text);
  }
}

static void substitute(Expression& formula, const V2Rule& rule, const Expression& e) {
  std::vector<std::pair<Expression*, std::size_t>> uses;
  core::visit_expression_nodes(formula, [&](Expression& node) {
    if (node.kind != "identifier")
      return;
    const auto it = std::ranges::find(rule.params, node.name);
    if (it != rule.params.end())
      uses.emplace_back(&node, static_cast<std::size_t>(it - rule.params.begin()));
  });
  for (const auto& [node, index] : uses)
    *node = e.args[index];
}

// Project single-return functions for static checks only. The executable
// tree keeps all argument evaluations, including unused draws. Recursive
// or large formulas stay dynamic. Count every use, including repeated
// arguments. Copies must not share children with the executable tree.
Expression analysis_formula(const V2Program& program, const Expression& source,
                            const std::set<std::string>& functions,
                            const std::function<void(Expression&)>& resolve_slot = {}) {
  if (!resolve_slot && !core::expression_calls_any(source, functions))
    return source;
  int nodes = 4096;
  const auto detach = [&](Expression& e, const auto& self) -> bool {
    if (--nodes < 0)
      return false;
    for (auto* child : {&e.index, &e.expr, &e.left, &e.right}) {
      if (*child) {
        *child = std::make_shared<Expression>(**child);
        if (!self(**child, self))
          return false;
      }
    }
    for (auto& arg : e.args)
      if (!self(arg, self))
        return false;
    // Resolve from the inside out, including slots introduced by an
    // expanded return formula. Never mutate the executable expression.
    if (resolve_slot && e.kind == "indexed")
      resolve_slot(e);
    return true;
  };
  auto value = source;
  if (!detach(value, detach))
    return source;
  int remaining = 32;
  core::visit_expression_nodes(value, [&](Expression& call) {
    while (call.kind == "call" && remaining > 0) {
      auto rule = std::ranges::find(program.rules, call.callee, &V2Rule::name);
      if (rule == program.rules.end() || rule->params.size() != call.args.size() ||
          rule->body.size() != 1 || rule->body.front().kind != "v2_return" ||
          !rule->body.front().expr)
        return;
      --remaining;
      auto body = parse_expression(*rule->body.front().expr, rule->line);
      substitute(body, *rule, call);
      if (!detach(body, detach))
        return;
      call = std::move(body);
    }
  });
  return value;
}

// Dynamic operands remain the program's responsibility. A constant that
// cannot be emitted as one literal still needs a proof of integrality.
// A single-argument halt also stores its expression in target. Only
// these statement kinds actually write the named storage.
void visit_writes(const V2Statement& s, const auto& visit) {
  if (s.target && (s.kind == "v2_assign" || s.kind == "v2_update" || s.kind == "v2_read"))
    visit(*s.target);
  for (const auto& output : s.outputs)
    visit(output.target);
}

bool invalid_static_integer(const Expression& expression,
                            const std::map<std::string, Expression>& constants, int min, int max) {
  const auto literal = core::validation_literal(expression, constants);
  if (!literal) {
    // A value may be known even when obtaining it has an effect. Do not
    // replace an actual random() here, even if its contribution is zero.
    if (const auto range = core::integer_bounds(expression, constants, {}))
      return range->second < min || range->first > max;
    return core::is_numeric_constant(expression, constants);
  }
  const auto number = core::numeric_value_of_expression(*literal, constants);
  return !number || std::trunc(*number) != *number || *number < min || *number > max;
}

// The same position checks apply before and after resolving initializer
// dependencies. A digit position can be negative, a bit index cannot.
void validate_position(const Expression& node, int line, const std::set<std::string>& functions,
                       const auto& invalid) {
  if (node.kind == "call" && !functions.contains(node.callee)) {
    const auto name = lower_ascii_text(node.callee);
    if ((name == "digit_at" || name == "digit_add" || name == "digit_set") &&
        node.args.size() >= 2 && invalid(node.args[1], std::numeric_limits<int>::min(),
                                         std::numeric_limits<int>::max()))
      throw ParseError("Digit position for '" + node.callee + "' must be an integer", line);
    const bool mask = name == "bit_mask" && node.args.size() == 1;
    const bool indexed_bit =
        node.args.size() == 2 &&
        (name == "bit_has" || name == "bit_set" || name == "bit_clear" || name == "bit_toggle");
    if ((mask || indexed_bit) && invalid(node.args.back(), 0, 27))
      throw ParseError("Bit index for '" + node.callee + "' must be an integer in 0..27", line);
  }
}

// Keep source bindings separate from the flattened register names of bank
// elements. Retain the usual names in listings whenever they are unambiguous.
void bind_state_banks(V2Program& program, const std::map<std::string, Expression>& constants,
                      const std::set<std::string>& functions) {
  std::map<std::string, V2StateField*> banks;
  std::set<std::string> bank_names;
  std::set<std::string> names;
  for (auto& field : program.state) {
    if (field.bank) {
      banks.emplace(core::state_bank_key(field), &field);
      bank_names.insert(field.bank->name);
    }
    names.insert(field.name);
  }
  for (const auto& c : program.consts)
    names.insert(c.name);
  // A standalone parse may contain unresolved names. Check declared storage
  // here and leave unbound names to the compiler's normal scope checks.
  const auto declared = names;
  const auto inspect = [&](const std::string& text, int line) {
    const auto invalid = [&](const Expression& value, int lo, int hi) {
      const auto projected = analysis_formula(program, value, functions);
      return !core::expression_calls_any(projected, functions) &&
             invalid_static_integer(projected, constants, lo, hi);
    };
    const auto expr = parse_expression(text, line);
    core::visit_expression_nodes(expr, [&](const Expression& node) {
      if (node.kind == "identifier") {
        if (bank_names.contains(node.name))
          throw ParseError("Indexed state '" + node.name + "' requires an index", line);
        names.insert(node.name);
      }
      validate_position(node, line, functions, invalid);
      if (node.kind != "indexed" || !node.index)
        return;
      const auto key = core::bank_member_key(node.base, node.field);
      const auto it = banks.find(key);
      if (it == banks.end()) {
        if (declared.contains(node.base) || bank_names.contains(node.base))
          throw ParseError("Unknown indexed state '" + key + "'", line);
        return;
      }
      const auto& bank = *it->second->bank;
      if (invalid(*node.index, bank.min, bank.max))
        throw ParseError("Index '" + core::expression_source(*node.index) + "' for '" + key +
                             "' must be an integer in " + std::to_string(bank.min) + ".." +
                             std::to_string(bank.max),
                         line);
    });
  };
  for (const auto& field : program.state)
    visit_field_initializers(field, [&](const std::string& item) {
      if (!item.starts_with("stack."))
        inspect(item, field.line);
    });
  const auto scan = [&](const auto& statements) {
    visit_statements(statements,
                     [&](const V2Statement& s) { core::visit_statement_expressions(s, inspect); });
  };
  scan(program.body);
  for (const auto& rule : program.rules) {
    names.insert(rule.params.begin(), rule.params.end());
    scan(rule.body);
  }
  for (auto& [key, field] : banks) {
    const auto start = field->name + "_";
    for (auto it = names.lower_bound(start); it != names.end() && it->starts_with(start); ++it) {
      int index;
      const auto end = it->data() + it->size();
      const auto parsed = std::from_chars(it->data() + start.size(), end, index);
      if (parsed.ec != std::errc{} || parsed.ptr != end || index < field->bank->min ||
          index > field->bank->max || *it != core::state_bank_element_name(*field, index))
        continue;
      auto& prefix = field->bank->storage_prefix;
      prefix = "__mkpro_bank_" + field->name;
      while (std::any_of(names.begin(), names.end(),
                         [&](const auto& name) { return name.starts_with(prefix); }))
        prefix += "_";
      names.insert(prefix);
      break;
    }
  }
}

// The backend allocates by name. Give overlapping bindings distinct names
// and record which state each call (including nested calls) can modify.
NamesByFunction bind_parameters(V2Program& program, const std::vector<SourceLine>& lines,
                                const std::map<std::string, std::string>& source_names,
                                NamesByFunction& bank_accesses) {
  if (program.rules.empty())
    return {};
  NamesByFunction owners, calls, writes;
  std::map<std::string, const V2Rule*> same_arguments;
  std::set<std::string> called;
  std::map<std::string, std::size_t> arity;
  std::set<std::string> returns_value;
  for (const auto& rule : program.rules) {
    arity.emplace(rule.name, rule.params.size());
    visit_statements(rule.body, [&](const V2Statement& s) {
      if (s.kind == "v2_return")
        returns_value.insert(rule.name);
    });
    for (const auto& param : rule.params)
      owners[param].insert(rule.name);
    if (rule.body.size() == 1 && rule.body.front().kind == "v2_return")
      same_arguments.emplace(rule.name, &rule);
  }
  // Check all call sites before inlining, constant folding or removing dead code.
  const auto check_call = [&](const std::string& name, std::size_t count, bool value, int line) {
    const auto it = arity.find(name);
    if (it == arity.end())
      return;
    called.insert(name);
    const auto original = source_names.find(name);
    const auto& display = original == source_names.end() ? name : original->second;
    if (it->second != count)
      throw ParseError("Function '" + display + "' expects " + std::to_string(it->second) +
                           (it->second == 1 ? " argument, got " : " arguments, got ") +
                           std::to_string(count),
                       line);
    if (value && !returns_value.contains(name))
      throw ParseError("Function '" + display +
                           "' has no return value and cannot be used in an expression",
                       line);
  };
  std::set<std::string> names;
  for (const auto& field : program.state) {
    names.insert(field.name);
    if (field.bank)
      names.insert(field.bank->name);
  }
  for (const auto& c : program.consts)
    names.insert(c.name);
  const auto collect_free = [&](const auto& body, const V2Rule* rule) {
    visit_statements(body, [&](const V2Statement& s) {
      if (s.kind == "v2_invoke" && s.name) {
        check_call(*s.name, s.args.size(), false, s.line);
        same_arguments.erase(*s.name);
        if (rule)
          calls[rule->name].insert(*s.name);
      }
      if (rule) {
        const auto written = [&](const std::string& target) {
          const auto name = trim(target.substr(0, target.find('[')));
          if (std::find(rule->params.begin(), rule->params.end(), name) == rule->params.end())
            writes[rule->name].insert(name);
        };
        visit_writes(s, written);
      }
      core::visit_statement_expressions(s, [&](const std::string& text, int line) {
        const auto expr = parse_expression(text, line);
        core::visit_expression_nodes(expr, [&](const Expression& node) {
          if (rule && node.kind == "indexed")
            bank_accesses[rule->name].insert(core::bank_member_key(node.base, node.field));
          if (node.kind != "call")
            return;
          check_call(node.callee, node.args.size(), true, line);
          if (rule)
            calls[rule->name].insert(node.callee);
          const auto it = same_arguments.find(node.callee);
          if (it == same_arguments.end())
            return;
          const auto& params = it->second->params;
          if (rule || !std::equal(params.begin(), params.end(), node.args.begin(), node.args.end(),
                                  [](const auto& param, const Expression& arg) {
                                    return arg.kind == "identifier" && arg.name == param;
                                  }))
            same_arguments.erase(it);
        });
        core::visit_variable_names(expr, [&](const std::string& name) {
          if (!rule ||
              std::find(rule->params.begin(), rule->params.end(), name) == rule->params.end())
            names.insert(name);
        });
      });
    });
  };
  collect_free(program.body, nullptr);
  for (const auto& rule : program.rules)
    collect_free(rule.body, &rule);
  for (auto& rule : program.rules) {
    // A pure leaf called only as f(x, y) with the matching parameters
    // already has its inputs in place. No local copy can differ from them.
    if (called.contains(rule.name) && same_arguments.contains(rule.name) &&
        calls[rule.name].empty())
      continue;
    // Independent functions can share parameter storage. Keep that opportunity
    // for the register allocator and for merging similar function bodies.
    std::set<std::string> reachable;
    const auto follow = [&](const std::string& name, const auto& self) -> void {
      for (const auto& callee : calls[name])
        if (reachable.insert(callee).second)
          self(callee, self);
    };
    follow(rule.name, follow);
    for (const auto& fn : reachable) {
      if (auto found = writes.find(fn); fn != rule.name && found != writes.end())
        writes[rule.name].insert(found->second.begin(), found->second.end());
      if (auto found = bank_accesses.find(fn); fn != rule.name && found != bank_accesses.end())
        bank_accesses[rule.name].insert(found->second.begin(), found->second.end());
    }
    std::map<std::string, std::string> local;
    for (auto& param : rule.params) {
      const auto& others = owners.at(param);
      if (!names.contains(param) && std::none_of(others.begin(), others.end(), [&](const auto& fn) {
            return fn != rule.name && reachable.contains(fn);
          }))
        continue;
      std::string name = "__mkpro_param_" + rule.name + "_" + param;
      while (names.contains(name) || std::any_of(lines.begin(), lines.end(), [&](const auto& src) {
               return src.text.find(name) != std::string::npos;
             }))
        name += "_";
      names.insert(name);
      local.emplace(param, name);
      param = std::move(name);
    }
    if (local.empty())
      continue;
    visit_statements(rule.body, [&](V2Statement& s) {
      core::visit_statement_expressions(s, [&](std::string& text, int line) {
        auto expr = parse_expression(text, line);
        bool changed = false;
        core::visit_variable_names(expr, [&](std::string& name) {
          if (auto it = local.find(name); it != local.end()) {
            name = it->second;
            changed = true;
          }
        });
        if (changed)
          text = core::expression_source(expr);
      });
      if (s.items)
        for (auto& item : *s.items)
          if (item.expr)
            item.expr = parse_expression(item.name, item.line);
    });
  }
  return writes;
}

// Arithmetic operands need values, whereas &&, || and membership need control
// flow. Materialize a flag at the point of use. Each short-circuit operand
// owns its own prelude, including inside the test of a loop.
class ValueExpressions {
  using Statements = std::vector<V2Statement>;
  V2Program& program_;
  const std::vector<SourceLine>& lines_;
  std::set<std::string> effectful_functions_;
  std::set<std::string> observable_calls_;
  NamesByFunction writes_;
  NamesByFunction bank_accesses_;
  std::set<std::string> user_functions_;
  std::size_t next_ = 0;

  static bool logical(const Expression& e) {
    return e.op == "&&" || e.op == "||" || e.op == "!" || e.op == "in";
  }

  std::string temporary(std::string type, int line) {
    std::string name;
    do {
      name = "__mkpro_value_" + std::to_string(++next_);
    } while (std::any_of(lines_.begin(), lines_.end(), [&](const SourceLine& source) {
      return source.text.find(name) != std::string::npos;
    }));
    program_.state.push_back(V2StateField{.name = name, .type = std::move(type), .line = line});
    return name;
  }

  static V2Statement assign(const std::string& target, std::string value, int line) {
    return V2Statement{
        .kind = "v2_assign", .target = target, .expr = std::move(value), .line = line};
  }

  V2Statement condition(Expression e, int line) {
    if (e.op == "!") {
      auto node = condition(std::move(*e.expr), line);
      node.negated = !node.negated;
      return node;
    }
    V2Statement node{.kind = "v2_condition", .line = line};
    if (e.op == "&&" || e.op == "||") {
      node.op = e.op;
      node.body.push_back(condition(std::move(*e.left), line));
      node.body.push_back(condition(std::move(*e.right), line));
      return node;
    }
    if (e.op == "in") {
      value(*e.left, node.body, line);
      node.predicate = V2Predicate{.kind = "v2_contains",
                                   .collection = e.right->name,
                                   .item = core::expression_source(*e.left)};
    } else if (is_comparison_operator(e.op)) {
      value(e, node.body, line);
      node.predicate = V2Predicate{.kind = "v2_compare",
                                   .left = core::expression_source(*e.left),
                                   .op = e.op,
                                   .right = core::expression_source(*e.right)};
    } else {
      value(e, node.body, line);
      node.predicate = V2Predicate{
          .kind = "v2_compare", .left = core::expression_source(e), .op = "!=", .right = "0"};
    }
    return node;
  }

  void capture(Expression& e, Statements& before, int line) {
    const auto name = temporary("packed", line);
    before.push_back(assign(name, core::expression_source(e), line));
    e = Expression{.kind = "identifier", .name = name};
  }

  static bool contains_test(const Expression& e) {
    return logical(e) || (e.index && contains_test(*e.index)) ||
           (e.expr && contains_test(*e.expr)) || (e.left && contains_test(*e.left)) ||
           (e.right && contains_test(*e.right)) ||
           std::any_of(e.args.begin(), e.args.end(), contains_test);
  }

  bool needs_left_capture(const Expression& left, const Expression& right) const {
    // Both short-circuit tests and user calls can be lifted out of the
    // expression. Save earlier reads before a later call can change them.
    if (left.kind == "number" || left.kind == "string")
      return false;
    const bool lifted_call = core::expression_calls_any(right, effectful_functions_);
    if (!lifted_call && !contains_test(right))
      return false;
    // A pure formula can wait until after an input. Emitting a temporary
    // before read() would overwrite the user's answer in X. Only observable
    // calls and storage potentially changed by the RHS require a snapshot.
    if (core::expression_calls_any(left, effectful_functions_))
      return true;
    std::set<std::string> modified;
    collect_writes(right, modified);
    if (modified.empty())
      return false;
    // A user formula may read globals not mentioned at this call site.
    bool affected = core::expression_calls_any(left, observable_calls_);
    core::visit_variable_names(left, [&](const auto& name) { affected |= modified.contains(name); });
    return affected;
  }

  void preserve_left(Expression& left, const Expression& right, Statements& before, int line) {
    if (needs_left_capture(left, right))
      capture(left, before, line);
  }

  // A projection proves the value, never permission to drop its effects.
  Expression known_formula(const Expression& e) const {
    if (fixed_slots_.empty())
      return analysis_formula(program_, e, user_functions_);
    return analysis_formula(program_, e, user_functions_, [&](Expression& part) {
      if (const auto it = fixed_slots_.find(storage_key(part)); it != fixed_slots_.end())
        part = it->second;
    });
  }

  bool may_hold_hex(const Expression& e) const {
    if (e.kind == "call")
      return mixed_mask_results_.contains(e.callee) || possible_hex_.contains(e.callee + "()") ||
             (mask(e) && !decimal_mask(e));
    if (e.kind != "identifier" && e.kind != "indexed")
      return false;
    auto key = storage_key(e);
    if (key.empty() && e.kind == "indexed")
      key = core::bank_member_key(e.base, e.field);
    return possible_hex_.contains(binding(scope_, key));
  }

  bool mixed_equality(const Expression& a, const Expression& b) const {
    const bool ma = mask(a), mb = mask(b);
    if (ma && mb)
      return false;
    // A keyboard value can denote a decimal mask even if its producer
    // has no bitwise operations. Only a hex-capable side needs the tie test.
    const auto candidate = [&](const Expression& e) {
      return !core::is_numeric_constant(e, named_constants_) || mask(e);
    };
    return (may_hold_hex(a) && candidate(b)) || (may_hold_hex(b) && candidate(a));
  }

  // A return can select either a number or a mask. Subtraction alone
  // aliases 8.0A and 8.1, while XOR alone ignores the leading digit and
  // aliases 7.1 and 8.1. Test the bits only on a numeric tie. Capture both
  // operands in order so the comparison never repeats a call or a read.
  void lower_mixed_equality(Expression& left, Expression& right, Statements& before, int line,
                            bool predicate = false) {
    using core::emit::binary_expression;
    const bool fields = left.kind == "identifier" && right.kind == "identifier";
    // A stable local is reflexive regardless of its incoming representation.
    if (fields && left.name == right.name) {
      right = left = core::number_expression("1");
      return;
    }
    Expression numeric;
    if (predicate && fields) {
      // A separate numeric test lets a preceding bit update compare the old
      // value retained in Y. Recheck the original words only on a tie.
      const auto tied = temporary("flag", line);
      before.push_back(V2Statement{
          .kind = "v2_if",
          .predicate = V2Predicate{.kind = "v2_compare", .left = left.name,
                                   .op = "==", .right = right.name},
          .then_body = {assign(tied, "1", line)},
          .else_body = {assign(tied, "0", line)},
          .line = line,
          .has_else_body = true});
      numeric = Expression{.kind = "identifier", .name = tied};
    } else {
      for (auto* operand : {&left, &right}) {
        value(*operand, before, line);
        if (operand->kind != "number")
          capture(*operand, before, line);
      }
      numeric = binary_expression(left, "==", right);
    }
    compare_masks(left, right);
    auto both = binary_expression(std::move(numeric), "&&", binary_expression(left, "==", right));
    value(both, before, line);
    left = std::move(both);
    right = core::number_expression("1");
  }

  // Expose an input at function entry at the actual call site. A parameter
  // store before the read could append digits to X; deferring the whole
  // call to the inliner could fuse a prompt across a dead assignment.
  bool bind_entry_read(Expression& e, Statements& before) {
    if (e.kind != "call" || !user_functions_.contains(e.callee))
      return false;
    const auto it = std::ranges::find(program_.rules, e.callee, &V2Rule::name);
    if (it == program_.rules.end() || it->body.size() < 2 || it->params.size() != e.args.size())
      return false;
    const auto& input = it->body.front();
    const auto& result = it->body.back();
    if (!input.target || !is_identifier_text(*input.target) ||
        std::ranges::find(it->params, *input.target) != it->params.end() ||
        result.kind != "v2_return" || !result.expr)
      return false;
    // A read belongs to the prompt when it is on the unconditional
    // evaluation path. Its position inside an arithmetic tree is irrelevant.
    // Keep the writes and parameter snapshots in their original order.
    std::set<std::string> destinations{*input.target};
    std::optional<Expression> transform;
    if (input.kind == "v2_assign" && input.expr) {
      transform = parse_expression(*input.expr, input.line);
      auto forbidden = observable_calls_;
      forbidden.erase("read");
      if (core::expression_calls_any(*transform, forbidden) ||
          !core::expression_calls_any(*transform, std::set<std::string>{"read"}) ||
          contains_test(*transform))
        return false;
    } else if (input.kind != "v2_read") {
      return false;
    }
    auto formula = parse_expression(*result.expr, result.line);
    if (core::expression_calls_any(formula, observable_calls_))
      return false;
    for (std::size_t n = 1; n + 1 < it->body.size(); ++n) {
      const auto& step = it->body[n];
      if ((step.kind != "v2_update" && step.kind != "v2_assign") ||
          !step.target || !is_identifier_text(*step.target) ||
          std::ranges::find(it->params, *step.target) != it->params.end() || !step.expr)
        return false;
      const auto rhs = parse_expression(*step.expr, step.line);
      if (!core::expression_is_call_free(rhs) || contains_test(rhs))
        return false;
      destinations.insert(*step.target);
    }
    if (std::ranges::any_of(e.args, [&](const auto& a) {
          return core::expression_calls_any(a, effectful_functions_);
        }))
      return false;
    for (auto& arg : e.args) {
      bool aliases = !core::expression_is_call_free(arg);
      core::visit_variable_names(arg, [&](const auto& name) { aliases |= destinations.contains(name); });
      if (aliases) {
        value(arg, before, input.line);
        capture(arg, before, input.line);
      }
    }
    substitute(formula, *it, e);
    if (transform) {
      substitute(*transform, *it, e);
      value(*transform, before, input.line);
      before.push_back(assign(*input.target, core::expression_source(*transform), input.line));
    } else if (before.empty()) {
      before.push_back(input);
    } else {
      // A private read can move to the prompt, ahead of the pure
      // argument snapshots. Keep the actual write after the snapshots.
      const auto answer = temporary("packed", input.line);
      before.push_back(V2Statement{.kind = "v2_read", .target = answer, .line = input.line,
                                   .expression_input = true});
      before.push_back(assign(*input.target, answer, input.line));
    }
    for (std::size_t n = 1; n + 1 < it->body.size(); ++n) {
      auto update = it->body[n];
      auto rhs = parse_expression(*update.expr, update.line);
      substitute(rhs, *it, e);
      update.expr = core::expression_source(rhs);
      before.push_back(std::move(update));
    }
    e = std::move(formula);
    return true;
  }

  void value(Expression& e, Statements& before, int line) {
    bind_entry_read(e, before);
    if ((e.op == "==" || e.op == "!=") && mixed_equality(*e.left, *e.right))
      return lower_mixed_equality(*e.left, *e.right, before, line);
    // Resolve before comparisons turn into mutable flag temporaries. A
    // constant return does not make the actual arguments optional.
    if (e.kind == "call" && e.callee == "pow" && !user_functions_.contains(e.callee) &&
        e.args.size() == 2 && e.args[1].kind != "number") {
      const auto projected = known_formula(e.args[1]);
      if (!core::expression_calls_any(projected, user_functions_)) {
        const auto n = core::validation_literal(projected, index_constants_);
        if (n && core::emit::integer_power_exponent(core::numeric_value_of_expression(*n, {}))) {
          if (core::expression_calls_any(e.args[1], effectful_functions_)) {
            arguments(e.args, before, line, e.callee);
            if (core::expression_calls_any(e.args[1], effectful_functions_))
              capture(e.args[1], before, line);
          } else {
            value(e.args.front(), before, line);
          }
          e.args[1] = *n;
          ++resolved_powers_;
          return;
        }
      }
    }
    if (e.kind == "call" && e.callee == "entered" && e.args.empty() &&
        !user_functions_.contains(e.callee)) {
      // The manual answer is already in X. Bind it before the expression
      // loads any other operand, even when it is the right argument.
      capture(e, before, line);
      return;
    }
    if (e.kind == "call" && e.callee == "read" && e.args.empty()) {
      // Keyboard entry (in particular Сх) replaces X. Give each input its
      // own stop before evaluating the containing arithmetic, so no pending
      // operand has to survive in X. Conditions own their own preludes.
      const auto name = temporary("packed", line);
      before.push_back(V2Statement{.kind = "v2_read", .target = name, .line = line,
                                   .expression_input = true});
      e = Expression{.kind = "identifier", .name = name};
      return;
    }
    // Keep remainder zero tests in the same form as explicit comparisons.
    // Materializing a flag first loses the proof of a preceding integer roll.
    if (e.op == "!" && e.expr && e.expr->op == "%") {
      e = Expression{.kind = "binary", .op = "==", .left = std::move(e.expr),
                     .right = std::make_shared<Expression>(Expression{.kind = "number", .raw = "0"})};
    }
    if (logical(e)) {
      // Fold a constant test before it acquires a flag and a branch.
      // At this stage calls still need validation and ordering.
      // Resolve identifiers before short-circuit folding can erase an
      // undeclared name. Literal-only conditions need no flag storage.
      bool has_name = false;
      core::visit_variable_names(e, [&](const auto&) { has_name = true; });
      // A declared scalar in the skipped arm needs no flag either. Keep
      // unknown names, unindexed banks and calls for source diagnostics.
      const bool declared_rhs = (e.op == "||" || e.op == "&&") && e.left->kind == "number" &&
          e.right->kind == "identifier" &&
          std::ranges::any_of(program_.state, [&](const V2StateField& field) {
            return field.name == e.right->name && !field.bank &&
                   (field.type == "packed" || field.type == "flag" || field.type == "counter");
          });
      if ((!has_name || declared_rhs) && core::expression_is_call_free(e)) {
        if (auto literal = core::fold_numeric_constant(e, {})) {
          e = std::move(*literal);
          return;
        }
      }
      auto test = conditional_statement(condition(std::move(e), line), false, false);
      const auto name = temporary("flag", line);
      test.then_body.push_back(assign(name, "1", line));
      test.else_body.push_back(assign(name, "0", line));
      test.has_else_body = true;
      before.push_back(std::move(test));
      e = Expression{.kind = "identifier", .name = name};
      return;
    }
    if (e.index)
      value(*e.index, before, line);
    if (e.expr)
      value(*e.expr, before, line);
    // A pure logical operand may generate a whole branch. Delay that
    // branch until the mandatory input on its right has consumed X.
    // Never pull an input through a short-circuit guard or another effect.
    if (e.left && e.right && contains_test(*e.left) &&
        !core::expression_calls_any(*e.left, effectful_functions_) &&
        core::expression_calls_any(*e.right, std::set<std::string>{"read"}) &&
        !needs_left_capture(*e.left, *e.right)) {
      value(*e.right, before, line);
      value(*e.left, before, line);
      return;
    }
    if (e.left)
      value(*e.left, before, line);
    if (e.right) {
      if (e.left)
        preserve_left(*e.left, *e.right, before, line);
      value(*e.right, before, line);
    }
    arguments(e.args, before, line, e.callee);
  }

  void arguments(std::vector<Expression>& args, Statements& before, int line,
                 const std::string& callee = {}, bool stack_inputs = false) {
    // These arithmetic expansions reuse or reorder their operands. Save
    // observable arguments in source order before expanding the formula.
    const bool expand = stack_inputs || callee == "digit_set" || callee == "digit_add" ||
                        callee == "packed_add" || callee == "near_any" ||
                        (callee == "eq_any" && args.size() > 2) || callee == "diag_left_index" ||
                        callee == "diag_right_index" || callee == "bit_mask" ||
                        callee == "bit_has" || callee == "bit_set" || callee == "bit_clear" ||
                        callee == "bit_toggle";
    // A pure argument can still emit a branch or a temporary. If the
    // first observable argument reads the keyboard, lower its own prelude
    // first, just as for binary operators. Conditional reads stay guarded.
    auto first = std::find_if(args.begin(), args.end(), [&](const Expression& a) {
      return core::expression_calls_any(a, effectful_functions_);
    });
    const bool early = first != args.begin() && first != args.end() &&
        core::expression_calls_any(*first, std::set<std::string>{"read"}) &&
        std::none_of(args.begin(), first, [&](const Expression& a) {
          return needs_left_capture(a, *first);
        });
    if (early)
      value(*first, before, line);
    for (auto it = args.begin(); it != args.end(); ++it) {
      if (!early || it != first)
        value(*it, before, line);
      // digit_set reads the original number twice. A computed selector
      // is not a second copy of the value. Spatial loops likewise need
      // one stable coordinate, even when it comes from a singleton draw.
      const bool spatial = (callee == "neighbor_count" || callee == "line_count") &&
                           it != args.begin();
      const bool indexed_number = callee == "digit_set" && it == args.begin() &&
                                  it->index && !core::numeric_index_value(*it->index);
      if (indexed_number ||
          ((expand || spatial) && core::expression_calls_any(*it, observable_calls_))) {
        capture(*it, before, line);
        continue;
      }
      for (auto next = it + 1; next != args.end(); ++next) {
        const auto start = before.size();
        preserve_left(*it, *next, before, line);
        if (before.size() != start)
          break;
      }
    }
  }

  static bool may_contain_test(const std::string& text) {
    for (auto i = text.find_first_of("!&|i"); i != std::string::npos;
         i = text.find_first_of("!&|i", i + 1)) {
      if (text[i] == '&' || text[i] == '|' || (text[i] == '!' && text[i + 1] != '='))
        return true;
      if (text[i] == 'i' && i > 0 && text[i + 1] == 'n' && i + 2 < text.size() &&
          !is_identifier_continue(static_cast<unsigned char>(text[i - 1])) &&
          std::isspace(static_cast<unsigned char>(text[i + 2])))
        return true;
    }
    return false;
  }

  bool needs_ordering(const std::string& text) const {
    return may_contain_test(text) || text.find('(') != std::string::npos ||
           (!possible_hex_.empty() &&
            (text.find("==") != std::string::npos || text.find("!=") != std::string::npos));
  }

  void rewrite(std::string& text, Statements& before, int line, bool scalar_assignment = false) {
    if (!needs_ordering(text))
      return;
    auto expression = parse_expression(text, line);
    // A standalone x = int(read()) has no pending operand. Keep the
    // transform next to its input for fusion with a preceding pause.
    if (scalar_assignment && (core::emit::expression_leads_with_read(expression) ||
                              (expression.kind == "call" && expression.callee == "entered")))
      return;
    const auto start = before.size();
    const bool had_test = contains_test(expression);
    const auto powers = resolved_powers_;
    value(expression, before, line);
    if (had_test || start != before.size() || powers != resolved_powers_)
      text = core::expression_source(expression);
  }

  void collect_writes(const Expression& expression, std::set<std::string>& modified) const {
    core::visit_expression_nodes(expression, [&](const Expression& node) {
      if (node.kind == "call") {
        if (const auto it = writes_.find(node.callee); it != writes_.end())
          modified.insert(it->second.begin(), it->second.end());
      }
    });
  }

  // A decimal subtraction can borrow through A..F (8.0A - 8.10 gives
  // zero). XOR compares all seven nibbles without a decimal carry. It
  // discards the leading digit, so both operands must be known masks.
  // Binding identity is independent of register coalescing. A parameter
  // can share storage with another function's parameter of the same name.
  const V2Rule* scope_ = nullptr;
  static std::string binding(const V2Rule* owner, const std::string& name) {
    if (owner && std::ranges::find(owner->params, name) != owner->params.end())
      return owner->name + "():" + name;
    return name;
  }

  std::set<std::string> mask_fields_;
  std::set<std::string> decimal_mask_fields_;
  std::set<std::string> row_fields_;

  static bool bitwise_row(const Expression& e) {
    return e.kind == "call" && (e.callee == "bit_not" || e.callee == "bit_and" ||
                                e.callee == "bit_or" || e.callee == "bit_xor");
  }
  struct Facts {
    bool reachable = true;
    core::ReachingValues<bool> masks, rows;
    core::ReachingValues<core::IntegerBounds> integers;
    // The last store to a bank can prove a subsequent load through the
    // same selector even when the remaining slots hold ordinary numbers.
    std::map<std::string, std::string> indexed_masks;

    void forget_aliases(const std::string& name) {
      std::erase_if(indexed_masks, [&](const auto& entry) {
        return entry.second == name || entry.first == name ||
               name.starts_with(entry.first + "[") || entry.first.starts_with(name + ".");
      });
    }
    void invalidate(const std::string& name) {
      forget_aliases(name);
      masks.invalidate(name);
      rows.invalidate(name);
      integers.invalidate(name);
    }
    void intersect(const Facts& other) {
      if (!other.reachable)
        return;
      if (!reachable) {
        *this = other;
        return;
      }
      masks.intersect(other.masks);
      rows.intersect(other.rows);
      integers.intersect(other.integers);
      std::erase_if(indexed_masks, [&](const auto& entry) {
        const auto it = other.indexed_masks.find(entry.first);
        return it == other.indexed_masks.end() || it->second != entry.second;
      });
    }
  } facts_;
  std::vector<Facts> loop_exits_;
  std::map<std::string, core::ReachingValues<bool>> entry_masks_;
  std::map<std::string, Facts> return_facts_;
  std::set<std::string> mask_results_, mixed_mask_results_;
  // A may-fact survives joins even if another path stores a decimal.
  // The stronger reaching mask proof still permits the shorter XOR test.
  std::set<std::string> possible_hex_;
  std::set<std::string> masks_or_zero_;
  std::map<std::string, Expression> index_constants_;
  std::map<std::string, Expression> fixed_slots_;
  unsigned resolved_powers_ = 0;
  std::map<std::string, V2Rule> input_formulas_;
  std::map<std::string, Expression> named_constants_;

  // Exact slots can only alias through an unknown subscript. A dynamic
  // store kills the local bank facts, never facts about unrelated scalars.
  std::string storage_key(const Expression& e) const {
    if (e.kind == "identifier")
      return e.name;
    if (e.kind == "indexed" && e.index) {
      auto i = core::numeric_index_value(*e.index);
      if (!i && !core::expression_calls_any(*e.index, effectful_functions_)) {
        const auto index = analysis_formula(program_, *e.index, user_functions_);
        if (const auto literal = core::validation_literal(index, index_constants_))
          i = core::numeric_index_value(*literal);
      }
      if (i)
        return core::bank_member_key(e.base, e.field) + "[" + std::to_string(*i) + "]";
    }
    return {};
  }

  bool mask(const Expression& e) const {
    static const std::set<std::string> producers{
        "bit_and", "bit_or", "bit_not", "bit_xor", "bit_mask", "bit_set", "bit_toggle",
        "bit_clear", "cell_set", "cell_clear", "cell_toggle", "cell_mark"};
    if (!is_comparison_operator(e.op) && !core::expression_calls_any(e, observable_calls_) &&
        core::is_numeric_constant(e, named_constants_)) {
      if (const auto literal = core::validation_literal(e, named_constants_)) {
        const auto n = core::numeric_value_of_expression(*literal, {});
        return n && *n >= 8 && *n < 9;
      }
    }
    const auto key = storage_key(e);
    if (!key.empty() && (facts_.masks.find(key) || mask_fields_.contains(binding(scope_, key))))
      return true;
    if (e.kind == "call") {
      if (mask_results_.contains(e.callee) || mask_fields_.contains(e.callee + "()"))
        return true;
      if (!user_functions_.contains(e.callee))
        return producers.contains(e.callee);
      const auto result = analysis_formula(program_, e, user_functions_);
      return !core::expression_calls_any(result, user_functions_) && mask(result);
    }
    if (e.kind == "indexed") {
      const auto bank = core::bank_member_key(e.base, e.field);
      if (mask_fields_.contains(bank))
        return true;
      if (key.empty()) {
        if (const auto it = facts_.indexed_masks.find(bank);
            it != facts_.indexed_masks.end() && e.index && e.index->kind == "identifier" &&
            e.index->name == it->second)
          return true;
        // An unknown selector can still carry a known representation.
        // Check the reaching definition of every slot, not its initializer.
        for (const auto& field : program_.state) {
          if (!field.bank || core::state_bank_key(field) != bank)
            continue;
          for (long long i = field.bank->min; i <= field.bank->max; ++i) {
            const auto slot = bank + "[" + std::to_string(i) + "]";
            if (!facts_.masks.find(slot) && !mask_fields_.contains(binding(scope_, slot)))
              return false;
          }
          return true;
        }
      }
    }
    return false;
  }

  // AND with a decimal word only clears bits in each digit. Its result
  // cannot contain A..F, so two such masks compare with a single subtraction.
  bool decimal_mask(const Expression& e) const {
    if (e.kind == "number")
      return true;
    if (e.kind == "call" && e.callee == "bit_and" && !user_functions_.contains(e.callee))
      return std::ranges::any_of(e.args, [](const Expression& arg) {
        return arg.kind == "number";
      });
    const auto key = storage_key(e);
    return !key.empty() && decimal_mask_fields_.contains(binding(scope_, key));
  }

  bool needs_mask_comparison(const Expression& a, const Expression& b) const {
    return mask(a) && mask(b) && !(decimal_mask(a) && decimal_mask(b));
  }

  // Use the same control-flow joins when collecting call sites and when
  // selecting instructions. A loop test can fail on its first iteration.
  // An unconditional loop reaches its successor only through a break.
  static bool loop_statement(const V2Statement& s) {
    return s.kind == "v2_while" || s.kind == "v2_logical_while" ||
           s.kind == "v2_loop" || s.kind == "v2_control_loop";
  }

  std::optional<bool> known_condition(const V2Statement& s) const {
    return known_condition(s, named_constants_);
  }

  static std::optional<bool> known_condition(
      const V2Statement& s, const std::map<std::string, Expression>& constants) {
    if (s.kind == "v2_condition" && s.op && (*s.op == "&&" || *s.op == "||")) {
      const bool decisive = *s.op == "||";
      bool unknown = false;
      for (const auto& operand : s.body) {
        const auto result = known_condition(operand, constants);
        if (result == decisive)
          return decisive != s.negated;
        unknown |= !result;
      }
      if (!unknown)
        return !decisive != s.negated;
    }
    if ((s.kind != "v2_if" && s.kind != "v2_while" && s.kind != "v2_condition") ||
        !s.predicate || s.predicate->kind != "v2_compare")
      return std::nullopt;
    const auto& p = *s.predicate;
    const auto test = parse_expression("(" + p.left + ") " + p.op + " (" + p.right + ")", s.line);
    if (!core::expression_is_call_free(test))
      return std::nullopt;
    if (const auto literal = core::validation_literal(test, constants))
      if (const auto n = core::numeric_value_of_expression(*literal, constants))
        return (*n != 0) != s.negated;
    return std::nullopt;
  }

  // At a loop header only reachable writes can invalidate an invariant.
  // Stop scanning a path after a transfer. Nested loops and match branches
  // have their own exits and hence cannot terminate the surrounding scan.
  bool visit_reachable(std::span<const V2Statement> body, const auto& kill) const {
    const V2Statement* previous = nullptr;
    for (const auto& step : body) {
      const auto* prior = std::exchange(previous, &step);
      kill(step);
      if (step.is_loop_transfer() || step.kind == "v2_return" || step.kind == "v2_stop")
        return false;
      // Logical statements store their test on a child. Walk its
      // evaluated prefix below even if the outcome is already fixed:
      // a call in the prefix may still write to the index.
      const bool logical = step.has_logical_condition() && step.body.size() == 1;
      const auto test = known_condition(logical ? step.body.front() : step);
      if (step.kind == "v2_while") {
        if (test == false)
          continue;
        // A for header lowers to an assignment followed by a while. Only
        // use the adjacent definition for the first check, never the back edge.
        if (prior && prior->kind == "v2_assign" && prior->target && prior->expr &&
            step.predicate && step.predicate->left == *prior->target) {
          auto entry = step;
          entry.predicate->left = *prior->expr;
          if (known_condition(entry) == false)
            continue;
        }
      }
      if (step.kind == "v2_condition" && step.op &&
          (*step.op == "&&" || *step.op == "||")) {
        for (const auto& operand : step.body) {
          visit_reachable({&operand, 1}, kill);
          if (known_condition(operand) == (*step.op == "||"))
            break;
        }
      } else {
        visit_reachable(step.body, kill);
      }
      const bool then_live = test != false && visit_reachable(step.then_body, kill);
      const bool else_live = test != true && visit_reachable(step.else_body, kill);
      if (step.is_if() && !then_live && !else_live)
        return false;
      // Only discard arms when the selector and labels are exact integers.
      // Decimal labels use a different comparison from MK-61 subtraction.
      const auto exact = [&](const std::string& text) -> std::optional<int> {
        const auto e = parse_expression(text, step.line);
        if (core::expression_is_call_free(e))
          if (auto literal = core::validation_literal(e, named_constants_))
            return core::numeric_index_value(*literal);
        return std::nullopt;
      };
      auto selector = !step.cases.empty() && step.expr ? exact(*step.expr) : std::nullopt;
      bool selected = false;
      for (const auto& branch : step.cases) {
        bool possible = !selector;
        if (selector) {
          selected = std::ranges::any_of(branch.ranges, [&](const auto& range) {
            return range.min <= *selector && *selector <= range.max;
          });
          possible |= selected;
          for (const auto& label : branch.values) {
            const auto value = exact(label);
            possible |= !value || value == selector;
            selected |= value == selector;
          }
        }
        if (possible && branch.action)
          visit_reachable({branch.action.get(), 1}, kill);
        if (selected)
          break;
      }
      if (!selected && step.otherwise)
        visit_reachable({step.otherwise.get(), 1}, kill);
    }
    return true;
  }

  void enter_flow(const V2Statement& s) {
    if (loop_statement(s)) {
      const bool conditional = s.kind != "v2_loop" &&
                               (s.kind != "v2_control_loop" || !s.body.empty());
      // Every iteration sees the incoming definitions of storage the loop
      // cannot write. Include calls in tests, updates and raw outputs.
      const auto kill = [&](const V2Statement& step) {
        visit_writes(step, [&](const std::string& target) {
          const auto location = parse_expression(target, step.line);
          auto key = storage_key(location);
          if (key.empty()) {
            facts_.invalidate(core::bank_member_key(location.base, location.field));
            return;
          }
          // Retain a mask at the header only if every possible definition
          // preserves it. A later kill may invalidate an earlier copy.
          bool invariant = false;
          if (facts_.masks.find(key) && step.kind == "v2_assign" && step.expr) {
            const auto rhs = parse_expression(*step.expr, step.line);
            invariant = !core::expression_calls_any(rhs, effectful_functions_) && mask(rhs);
          }
          facts_.invalidate(key);
          if (invariant)
            facts_.masks.define(key, true);
        });
        visit_calls(step, [&](const std::string& name, const auto&) {
          if (auto it = writes_.find(name); it != writes_.end())
            for (const auto& global : it->second)
              facts_.invalidate(global);
        });
      };
      const bool skipped = known_condition(s) == false;
      for (;;) {
        const auto incoming = facts_.masks;
        kill(s);
        if (!skipped)
          for (const auto* body : {&s.body, &s.then_body, &s.else_body})
            visit_reachable(*body, kill);
        if (incoming == facts_.masks)
          break;
      }
      loop_exits_.push_back(conditional ? facts_ : Facts{.reachable = false});
      if (skipped)
        facts_.reachable = false;
    }
    forget_writes(s);
  }

  void follow_flow(auto& s, const auto& visit) {
    visit(s.body);
    if (!s.then_body.empty() || !s.else_body.empty()) {
      auto incoming = facts_;
      // Still visit dead code for source checks, but do not merge its
      // writes or its arguments into the live successor.
      if (const auto taken = known_condition(s)) {
        facts_.reachable &= *taken;
        incoming.reachable &= !*taken;
      }
      visit(s.then_body);
      std::swap(incoming, facts_);
      visit(s.else_body);
      facts_.intersect(incoming);
    }
    if (loop_statement(s)) {
      facts_ = std::move(loop_exits_.back());
      loop_exits_.pop_back();
    } else if (s.is_loop_transfer() || s.kind == "v2_stop" || s.kind == "v2_return") {
      if (s.kind == "v2_break" && !loop_exits_.empty())
        loop_exits_.back().intersect(facts_);
      facts_.reachable = false;
    }
  }

  void visit_calls(const V2Statement& s, const auto& bind) const {
    if (s.kind == "v2_invoke" && s.name) {
      std::vector<Expression> args;
      for (const auto& text : s.args)
        args.push_back(parse_expression(text, s.line));
      bind(*s.name, args);
    }
    core::visit_statement_expressions(s, [&](const std::string& text, int line) {
      if (text.find('(') == std::string::npos)
        return;
      // This is a may-execute walk. Source validation still sees both arms.
      const auto scan = [&](const Expression& e, const auto& self) -> void {
        if (e.kind == "call")
          bind(e.callee, e.args);
        for (auto* child : {&e.index, &e.expr, &e.left})
          if (*child)
            self(**child, self);
        if (e.right) {
          if ((e.op == "&&" || e.op == "||") && e.left && core::expression_is_call_free(*e.left))
            if (const auto test = core::validation_literal(*e.left, named_constants_))
              if (auto n = core::numeric_value_of_expression(*test, named_constants_);
                  n && (*n != 0) == (e.op == "||"))
                return;
          self(*e.right, self);
        }
        for (const auto& arg : e.args)
          self(arg, self);
      };
      scan(parse_expression(text, line), scan);
    });
  }

  // At entry a function can rely only on masks shared by every caller,
  // including globals read without passing them as arguments. At exit a
  // caller can rely only on definitions shared by every return. Repeat
  // until facts passed through wrappers and procedure stores agree.
  void infer_call_flow(const std::map<std::string, const V2Rule*>& rules) {
    std::map<std::string, core::ReachingValues<bool>> previous;
    std::set<std::string> results;
    const auto bind = [&](const std::string& name, const std::vector<Expression>& args) {
      const auto it = rules.find(name);
      if (!facts_.reachable || it == rules.end() || it->second->params.size() != args.size())
        return;
      auto incoming = facts_.masks;
      if (scope_)
        for (const auto& local : scope_->params)
          incoming.invalidate(local);
      for (std::size_t i = 0; i < args.size(); ++i)
        incoming.define(it->second->params[i], mask(args[i]) ? std::optional{true} : std::nullopt);
      const auto [entry, first] = entry_masks_.try_emplace(name, incoming);
      if (!first)
        entry->second.intersect(incoming);
    };
    const auto collect = [&](const V2Rule* rule, const auto& collect_rule) -> void {
      // An unfinished recursive summary promises no facts and may return.
      if (rule && !return_facts_.try_emplace(rule->name).second)
        return;
      auto saved = std::exchange(facts_, Facts{});
      const auto* caller = std::exchange(scope_, rule);
      if (rule && previous.contains(rule->name))
        facts_.masks = previous.at(rule->name);
      Facts exits{.reachable = false};
      bool all_mask_returns = true, any_mask_return = false;
      const auto inspect = [&](const V2Statement& s, const auto& self) -> void {
        enter_flow(s);
        visit_calls(s, bind);
        if (facts_.reachable && s.kind == "v2_invoke" && s.name && rules.contains(*s.name))
          collect_rule(rules.at(*s.name), collect_rule);
        if (s.kind == "v2_return" && facts_.reachable) {
          const bool returns_mask = s.expr && mask(parse_expression(*s.expr, s.line));
          all_mask_returns &= returns_mask;
          any_mask_return |= returns_mask;
          exits.intersect(facts_);
        }
        track_store(s);
        follow_flow(s, [&](const Statements& body) {
          for (const auto& child : body)
            self(child, self);
        });
        if (s.kind == "v2_match") {
          const auto branch = [&](const V2StatementPtr& action) {
            auto incoming = facts_;
            if (action)
              self(*action, self);
            std::swap(incoming, facts_);
            return incoming;
          };
          auto joined = branch(s.otherwise);
          for (const auto& arm : s.cases)
            joined.intersect(branch(arm.action));
          facts_ = std::move(joined);
        }
      };
      for (const auto& s : rule ? rule->body : program_.body)
        inspect(s, inspect);
      if (rule) {
        if (all_mask_returns && exits.reachable && !facts_.reachable)
          results.insert(rule->name);
        else if (any_mask_return)
          mixed_mask_results_.insert(rule->name);
        exits.intersect(facts_);
        return_facts_.at(rule->name) = std::move(exits);
      }
      scope_ = caller;
      facts_ = std::move(saved);
    };
    do {
      mixed_mask_results_.clear();
      mask_results_ = std::move(results);
      results.clear();
      previous = std::move(entry_masks_);
      entry_masks_.clear();
      return_facts_.clear();
      collect(nullptr, collect);
      // The next wave starts only at reachable expression calls. Walking
      // all rules would let an unused wrapper weaken a real callee's facts.
      for (const auto& rule : program_.rules)
        if (previous.contains(rule.name))
          collect(&rule, collect);
    } while (previous != entry_masks_ || results != mask_results_);
  }

  // A setup expression can initialize an empty set with a literal zero
  // instead of the canonical empty mask (8). Prove the representation
  // for every allowed value of a single keyboard input.
  bool starts_as_mask_or_zero(const Expression& e) const {
    if (!core::expression_is_call_free(e))
      return false;
    auto constants = named_constants_;
    const auto valid = [&] {
      const auto literal = core::validation_literal(e, constants);
      if (!literal)
        return false;
      const auto n = core::numeric_value_of_expression(*literal, {});
      return n && (*n == 0 || (*n >= 8 && *n < 9));
    };
    if (valid())
      return true;
    for (const auto& field : program_.state) {
      if (!field.initial_stack)
        continue;
      for (const auto& domain : program_.setup_input_domains) {
        if (domain.stack != *field.initial_stack || domain.values.empty())
          continue;
        if (std::ranges::all_of(domain.values, [&](int n) {
              constants[field.name] = core::number_expression(std::to_string(n));
              return valid();
            }))
          return true;
        constants.erase(field.name);
      }
    }
    return false;
  }

  // old = m; m = bit_or(m, b); old == m. OR only increases the
  // individual nibbles (AND only decreases them), so a change cannot
  // cancel in decimal subtraction. A zero initializer differs from any
  // result of either operation. The two stores must be adjacent.
  bool monotone_mask_update(const Statements& before, const Expression& a, const Expression& b,
                            int line) const {
    if (before.size() < 2 || a.kind != "identifier" || b.kind != "identifier" || a.name == b.name)
      return false;
    const auto& save = before[before.size() - 2];
    const auto& update = before.back();
    if (save.kind != "v2_assign" || update.kind != "v2_assign" || !save.expr || !update.expr ||
        !update.target || *save.expr != *update.target ||
        !((save.target == a.name && update.target == b.name) ||
          (save.target == b.name && update.target == a.name)) ||
        !masks_or_zero_.contains(binding(scope_, *update.target)))
      return false;
    const auto operation = parse_expression(*update.expr, line);
    return (operation.callee == "bit_or" || operation.callee == "bit_and") &&
           !user_functions_.contains(operation.callee) &&
           !core::expression_calls_any(operation, effectful_functions_) &&
           std::ranges::any_of(operation.args, [&](const Expression& operand) {
             return operand.kind == "identifier" && operand.name == *update.target;
           });
  }

  // A field, bank or function can carry non-BCD digits through copies.
  // Propagate the representation only if *all* its definitions agree.
  // Mixed stores and unknown parameters retain ordinary numeric semantics.
  void infer_masks() {
    std::map<std::string, std::vector<Expression>> definitions;
    // Save the caller's binding on copies, including actual arguments and
    // single-value returns. Function names and bank slots keep their keys.
    const auto define = [&](const std::string& key, Expression value) {
      if (value.kind == "identifier")
        value.name = binding(scope_, value.name);
      definitions[key].push_back(std::move(value));
    };
    const auto record = [&](const std::string& name, const std::string& rhs, int line) {
      define(binding(scope_, name), rhs.empty() || rhs.starts_with("stack.")
                                        ? Expression{} : parse_expression(rhs, line));
    };
    std::map<std::string, std::vector<std::string>> slots;
    for (const auto& field : program_.state) {
      const auto name = core::state_bank_key(field);
      if (field.bank) {
        for (int i = field.bank->min; i <= field.bank->max; ++i)
          slots[name].push_back(name + "[" + std::to_string(i) + "]");
      }
      std::size_t offset = 0;
      visit_field_initializers(field, [&](const auto& text) {
        record(name, text, field.line);
        if (field.bank && offset < slots[name].size())
          record(slots[name][offset++], text, field.line);
      });
    }
    for (const auto& c : program_.consts)
      record(c.name, c.expr, c.line);
    const auto store = [&](const std::string& name, const std::string& rhs, int line) {
      if (name.find('[') == std::string::npos)
        return record(name, rhs, line);
      const auto target = parse_expression(name, line);
      const auto bank = core::bank_member_key(target.base, target.field);
      record(bank, rhs, line);
      if (const auto key = storage_key(target); !key.empty())
        record(key, rhs, line);
      else
        for (const auto& slot : slots[bank])
          record(slot, rhs, line);
    };
    // Formal parameters are definitions too. Use every call site, so a
    // mixed numeric/mask function never inherits facts from just one caller.
    std::map<std::string, const V2Rule*> rules;
    for (const auto& rule : program_.rules)
      rules.emplace(rule.name, &rule);
    std::set<std::string> reachable;
    std::vector<const V2Rule*> pending;
    const auto bind = [&](const std::string& name, const std::vector<Expression>& args) {
      const auto it = rules.find(name);
      if (it != rules.end() && reachable.insert(name).second)
        pending.push_back(it->second);
      if (it == rules.end() || args.size() != it->second->params.size())
        return;
      for (std::size_t i = 0; i < args.size(); ++i)
        define(binding(it->second, it->second->params[i]), args[i]);
    };
    const auto collect = [&](const Statements& body, const std::string& fn) {
      visit_statements(body, [&](const V2Statement& s) {
        if (!rules.empty())
          visit_calls(s, bind);
        if (s.target && (s.kind == "v2_assign" || s.kind == "v2_update" || s.kind == "v2_read"))
          store(*s.target, s.kind == "v2_assign" ? *s.expr : "", s.line);
        if (s.kind == "v2_return" && s.expr)
          record(fn + "()", *s.expr, s.line);
        for (const auto& output : s.outputs)
          store(output.target, "", s.line);
      });
    };
    collect(program_.body, "");
    while (!pending.empty()) {
      scope_ = pending.back();
      pending.pop_back();
      collect(scope_->body, scope_->name);
    }
    scope_ = nullptr;
    // A row buffer may be empty (zero) before its first draw. A plain
    // packed digit, including 8, carries no evidence of video encoding.
    for (const auto& [key, values] : definitions) {
      if (std::ranges::any_of(values, bitwise_row) &&
          std::ranges::all_of(values, [](const Expression& e) {
            return bitwise_row(e) || (e.kind == "number" && e.raw == "0");
          }))
        row_fields_.insert(key);
    }
    bool changed;
    do {
      changed = false;
      for (const auto& [name, values] : definitions) {
        if (!possible_hex_.contains(name) &&
            std::ranges::any_of(values, [&](const Expression& e) { return may_hold_hex(e); })) {
          possible_hex_.insert(name);
          changed = true;
        }
        if (!decimal_mask_fields_.contains(name) &&
            std::ranges::all_of(values, [&](const Expression& e) { return decimal_mask(e); })) {
          decimal_mask_fields_.insert(name);
          changed = true;
        }
        if (!mask_fields_.contains(name) &&
            std::ranges::all_of(values, [&](const Expression& e) { return mask(e); })) {
          mask_fields_.insert(name);
          changed = true;
        }
      }
    } while (changed);
    for (const auto& field : program_.state) {
      if (field.bank || !field.initial || !possible_hex_.contains(field.name))
        continue;
      const auto& values = definitions.at(field.name);
      if (values.size() > 1 && starts_as_mask_or_zero(values.front()) &&
          std::all_of(values.begin() + 1, values.end(), [&](const Expression& e) { return mask(e); }))
        masks_or_zero_.insert(field.name);
    }
    if (!rules.empty())
      infer_call_flow(rules);
  }

  static void compare_masks(Expression& left, Expression& right) {
    left = Expression{.kind = "call", .callee = "bit_xor",
                      .args = {std::move(left), std::move(right)}};
    right = Expression{.kind = "number", .raw = "8"};
  }

  // Expose an unconditional keyboard read before any parameter stores.
  // Storing even a literal between a prompt and its read can append its
  // digits to the user's entry. Copy only stable arguments. Effectful
  // arguments must still run once, at their own source position.
  bool expand_input(Expression& node) const {
    if (node.kind != "call")
      return false;
    const auto it = input_formulas_.find(node.callee);
    if (it == input_formulas_.end() || it->second.params.size() != node.args.size() ||
        std::ranges::any_of(node.args, [&](const Expression& a) {
          return core::expression_calls_any(a, effectful_functions_);
        }))
      return false;
    const auto& rule = it->second;
    auto formula = parse_expression(*rule.body.front().expr, rule.line);
    substitute(formula, rule, node);
    node = std::move(formula);
    return true;
  }

  void prepare_operations(const std::map<std::string, Expression>& constants) {
    named_constants_ = constants;
    // Compute closed input summaries in dependency order. A recursive or
    // effectful unresolved call keeps the original call boundary.
    auto other_calls = effectful_functions_;
    other_calls.erase("read");
    const std::set<std::string> reads{"read"};
    std::size_t count;
    do {
      count = input_formulas_.size();
      for (const auto& rule : program_.rules) {
        if (input_formulas_.contains(rule.name) || rule.body.size() != 1 ||
            rule.body.front().kind != "v2_return" || !rule.body.front().expr)
          continue;
        auto formula = parse_expression(*rule.body.front().expr, rule.line);
        core::visit_expression_nodes(formula, [&](Expression& node) { expand_input(node); });
        if (!core::expression_calls_any(formula, reads) ||
            core::expression_calls_any(formula, other_calls))
          continue;
        auto summary = core::expression_source(formula);
        if (summary.size() > 4096)
          continue;
        input_formulas_.emplace(rule.name, rule).first->second.body.front().expr =
            std::move(summary);
      }
    } while (count != input_formulas_.size());
    infer_masks();
    // Initial values are executed by a separate installer. Share exactly
    // the same representation selection as for expressions in the body.
    for (auto& field : program_.state) {
      if (!field.initial || field.initial->find_first_of("!=") == std::string::npos)
        continue;
      const bool list = field.initial->starts_with('[');
      std::string values;
      visit_field_initializers(field, [&](std::string value) {
        normalize_expression(value, field.line);
        if (!values.empty())
          values += ", ";
        values += value;
      });
      field.initial = list ? "[" + values + "]" : values;
    }
  }

  // Project current scalar definitions into the same range evaluator used
  // for declaration checks. A bank bound must never apply to another slot.
  std::optional<core::IntegerBounds> integral_range(const Expression& e) const {
    if (auto range = facts_.integers.find(storage_key(e)))
      return *range;
    // Resolve the dividend independently: it may be a bank slot or a
    // nullary wrapper around a draw. The executable call remains in place.
    if (e.op == "%" && e.left && e.right) {
      const auto divisor = core::numeric_index_value(*e.right);
      if (divisor && *divisor > 0) {
        const auto dividend = integral_range(*e.left);
        if (dividend && dividend->first >= 0)
          return core::IntegerBounds{0, std::min<long long>(dividend->second, *divisor - 1)};
      }
    }
    if (core::expression_calls_any(e, user_functions_)) {
      const auto formula = analysis_formula(program_, e, user_functions_);
      if (core::expression_calls_any(formula, user_functions_))
        return std::nullopt;
      return integral_range(formula);
    }
    std::map<std::string, V2StateField> locals;
    core::BoundedFields fields;
    core::visit_variable_names(e, [&](const auto& name) {
      const auto* bounds = facts_.integers.find(name);
      if (!bounds || bounds->first < -99999999 || bounds->second > 99999999)
        return;
      auto& field = locals[name];
      field.type = "counter";
      field.min = static_cast<int>(bounds->first);
      field.max = static_cast<int>(bounds->second);
      fields[name] = &field;
    });
    return core::integer_bounds(e, named_constants_, fields);
  }

  bool normalize_expression(std::string& text, int line) const {
    if (text.find_first_of("!=") == std::string::npos &&
        (input_formulas_.empty() || text.find('(') == std::string::npos) &&
        (facts_.integers.empty() || (text.find("int") == std::string::npos &&
                                     text.find("min") == std::string::npos &&
                                     text.find("max") == std::string::npos)))
      return false;
    auto e = parse_expression(text, line);
    bool changed = false;
    core::visit_expression_nodes(e, [&](Expression& node) {
      changed |= expand_input(node);
      // Redundant fractional extraction can perturb the next draw. Keep
      // the operand, including any calls, in its original evaluation order.
      if (node.kind == "call" && node.callee == "int" && !user_functions_.contains("int") &&
          node.args.size() == 1 && !facts_.integers.empty() &&
          integral_range(node.args.front())) {
        Expression operand = std::move(node.args.front());
        node = std::move(operand);
        changed = true;
      }
      // Resolve an unambiguous scalar truth value before constructing
      // branches. Do not elide the read which established the range.
      if (&node == &e && node.op == "!" && node.expr && node.expr->kind == "identifier") {
        if (const auto* bound = facts_.integers.find(node.expr->name);
            bound && (bound->first > 0 || bound->second < 0 || bound->first == bound->second)) {
          node = core::number_expression(bound->first == 0 ? "1" : "0");
          changed = true;
        }
      }
      // Keep a pure remainder formula visible to both ! and !!. Testing
      // an opaque result instead can introduce a second К {x} before К СЧ.
      if (node.op == "!" && node.expr && !user_functions_.empty()) {
        auto& operand = node.expr->op == "!" && node.expr->expr ? node.expr->expr : node.expr;
        if (operand->kind == "call" && user_functions_.contains(operand->callee) &&
            !core::expression_calls_any(*operand, effectful_functions_)) {
          auto formula = analysis_formula(program_, *operand, user_functions_);
          if (formula.op == "%" && core::expression_is_call_free(formula)) {
            operand = std::make_shared<Expression>(std::move(formula));
            changed = true;
          }
        }
      }
      if (node.op == "!" && node.expr && node.expr->op == "!" && node.expr->expr) {
        const auto range = integral_range(*node.expr->expr);
        if (range && range->first >= 0 && range->second <= 1) {
          Expression operand = std::move(*node.expr->expr);
          node = std::move(operand);
          changed = true;
        }
      }
      // Keep exact reaching bounds for bank elements until the last
      // consumer. К max can affect the next draw even when it is a no-op.
      if (node.kind == "call" && (node.callee == "min" || node.callee == "max") &&
          !user_functions_.contains(node.callee) && node.args.size() == 2) {
        for (std::size_t i : {0U, 1U}) {
          const auto& arg = node.args[i];
          const auto& limit = node.args[1 - i];
          if (limit.kind != "number")
            continue;
          const auto* range = facts_.integers.find(storage_key(arg));
          const auto bound = core::integer_bounds(limit, named_constants_, {});
          if (range && bound && (node.callee == "min" ? range->second <= bound->first
                                                       : range->first >= bound->second)) {
            auto value = arg;
            node = std::move(value);
            changed = true;
            break;
          }
        }
      }
      if ((node.op == "==" || node.op == "!=") && needs_mask_comparison(*node.left, *node.right)) {
        compare_masks(*node.left, *node.right);
        changed = true;
      }
    });
    if (changed)
      text = core::expression_source(e);
    return changed;
  }

  void normalize_statement(V2Statement& s) {
    bool refresh = false;
    core::visit_statement_expressions(s, [&](std::string& text, int line) {
      refresh |= normalize_expression(text, line);
    });
    if (refresh && s.items)
      for (auto& item : *s.items)
        if (item.expr)
          item.expr = parse_expression(item.name, item.line);
    if (s.items && std::ranges::any_of(*s.items, [](const auto& item) {
          return item.kind == "literal" && item.text == ".";
        })) {
      auto& items = *s.items;
      const auto& fraction = items.back();
      const auto value = fraction.expr.value_or(
          Expression{.kind = "identifier", .name = fraction.name});
      const auto key = storage_key(value);
      const bool row = items.size() == 3 && items[0].kind == "source" &&
                       items[1].text == "." && fraction.kind == "source" && !fraction.width &&
                       (bitwise_row(value) || row_fields_.contains(key) || facts_.rows.find(key));
      // Promote only implicit decimal fields. Preserve inferred widths, and
      // leave a packed video row for the separate mantissa splice.
      if (!row) {
        for (auto& item : items) {
          if (item.kind != "source" || item.width)
            continue;
          const auto field = std::ranges::find(program_.state, item.name, &V2StateField::name);
          if (item.expr || field == program_.state.end() || field->type == "packed")
            item.width = 1;
        }
      }
    }
    if (s.predicate && (s.predicate->op == "==" || s.predicate->op == "!=")) {
      auto& p = *s.predicate;
      auto left = parse_expression(p.left, s.line);
      auto right = parse_expression(p.right, s.line);
      if (needs_mask_comparison(left, right)) {
        compare_masks(left, right);
        p.left = core::expression_source(left);
        p.right = "8";
      }
    }
  }

  void forget_writes(const V2Statement& s) {
    if (facts_.masks.empty() && facts_.integers.empty() && facts_.rows.empty() &&
        facts_.indexed_masks.empty())
      return;
    std::set<std::string> modified;
    if (!writes_.empty())
      core::visit_statement_expressions(s, [&](const std::string& text, int line) {
        if (text.find('(') != std::string::npos)
          collect_writes(parse_expression(text, line), modified);
      });
    for (const auto& name : modified)
      facts_.invalidate(name);
    for (const auto& output : s.outputs)
      facts_.invalidate(output.target.substr(0, output.target.find('[')));
  }

  void track_store(const V2Statement& s) {
    // Actual arguments use the incoming definitions. Only after binding
    // them may the callee's guaranteed writes replace the caller's facts.
    if (s.kind == "v2_invoke" && s.name && return_facts_.contains(*s.name)) {
      const auto& result = return_facts_.at(*s.name);
      facts_.reachable &= result.reachable;
      if (!writes_.contains(*s.name))
        return;
      for (const auto& name : writes_.at(*s.name)) {
        facts_.forget_aliases(name);
        facts_.masks.replace(name, result.masks);
        facts_.rows.replace(name, result.rows);
        facts_.integers.replace(name, result.integers);
      }
    }
    if (!s.target || (s.kind != "v2_assign" && s.kind != "v2_update" && s.kind != "v2_read"))
      return;
    const auto location = parse_expression(*s.target, s.line);
    const auto key = storage_key(location);
    if (key.empty()) {
      if (location.kind == "indexed") {
        const auto bank = core::bank_member_key(location.base, location.field);
        const auto rhs = s.kind == "v2_assign" && s.expr
                             ? parse_expression(*s.expr, s.line) : Expression{};
        const bool same = location.index && location.index->kind == "identifier" &&
                          !core::expression_calls_any(rhs, effectful_functions_) && mask(rhs);
        facts_.invalidate(bank);
        if (same)
          facts_.indexed_masks[bank] = location.index->name;
      }
      return;
    }
    facts_.forget_aliases(key);
    if (s.kind != "v2_assign" || !s.expr) {
      facts_.invalidate(key);
      if (s.kind == "v2_read" && location.kind == "identifier") {
        const auto field = std::ranges::find(program_.state, key, &V2StateField::name);
        if (field != program_.state.end() && field->type == "counter" && field->min && field->max)
          facts_.integers.define(key, core::IntegerBounds{*field->min, *field->max});
      }
      return;
    }
    const auto value = analysis_formula(program_, parse_expression(*s.expr, s.line), user_functions_);
    const auto range = integral_range(value);
    facts_.masks.define(key, mask(value) ? std::optional{true} : std::nullopt);
    const bool row = bitwise_row(value) || facts_.rows.find(storage_key(value));
    facts_.rows.define(key, row ? std::optional{true} : std::nullopt);
    facts_.integers.define(key, range);
  }

  // An intermediate fraction need not make a display field fractional.
  // For a small, single-input domain, prove the complete expression using
  // MK-61 decimal evaluation, including all intermediate rounding. This
  // proof supplies a width only and never rewrites executable arithmetic.
  static std::optional<core::IntegerBounds> finite_display_bounds(
      const Expression& formula, const std::map<std::string, Expression>& constants,
      const core::BoundedFields& fields, int line) {
    if (formula.kind != "binary" || !core::expression_is_call_free(formula))
      return std::nullopt;
    auto copy = parse_expression(core::expression_source(formula), line);
    std::string input;
    std::optional<core::IntegerBounds> domain;
    bool supported = true;
    std::vector<Expression*> reads;
    core::visit_expression_nodes(copy, [&](Expression& part) {
      if (part.kind == "number" || (part.kind == "identifier" && constants.contains(part.name)))
        return;
      if (part.kind != "identifier" && part.kind != "indexed") {
        supported &= part.op == "+" || part.op == "-" || part.op == "/" || part.op == "*";
        return;
      }
      const auto key = core::expression_source(part);
      if (input.empty()) {
        input = key;
        domain = core::integer_bounds(part, constants, fields);
      }
      supported &= key == input;
      reads.push_back(&part);
      part = core::number_expression("0");
    });
    if (!supported || !domain || domain->second - domain->first > 255)
      return std::nullopt;
    core::IntegerBounds result{99999999, -99999999};
    for (auto v = domain->first; v <= domain->second; ++v) {
      for (auto* read : reads)
        *read = core::number_expression(std::to_string(v));
      const auto value = core::integer_bounds(copy, constants, {});
      if (!value || value->first != value->second)
        return std::nullopt;
      result.first = std::min(result.first, value->first);
      result.second = std::max(result.second, value->second);
    }
    return result;
  }

  // Resolve widths while expressions still refer to declared fields. After
  // lifting a call or folding b+0, a temporary can look like an untyped digit.
  void resolve_display_fields(std::vector<DisplayItem>& items,
                              const std::map<std::string, Expression>& constants,
                              const core::BoundedFields& fields) {
    for (auto& item : items) {
      if (item.kind != "source" || (!item.width && items.size() == 1))
        continue;
      auto e = item.expr ? analysis_formula(program_, *item.expr, user_functions_)
                         : Expression{.kind = "identifier", .name = item.name};
      // Share the left-to-right arithmetic proof with infix addition.
      // Keep calls in the executable tree, including every argument effect.
      if (e.callee == "sum" && !user_functions_.contains(e.callee) &&
          !e.args.empty() && e.args.size() <= 64 && !core::integer_bounds(e, constants, fields)) {
        auto sum = e.args.front();
        for (std::size_t i = 1; i < e.args.size(); ++i)
          sum = core::emit::binary_expression(std::move(sum), "+", e.args[i]);
        e = std::move(sum);
      }
      if (core::expression_calls_any(e, observable_calls_))
        continue;
      // The one-digit floor display splices a bitwise row into the
      // mantissa. No decimal field is added for its packed payload.
      if (items.size() == 3 && &item == &items.back() && !item.width &&
          items[0].kind == "source" && !items[0].expr && items[0].width.value_or(1) == 1 &&
          items[1].kind == "literal" && items[1].text == "." && e.kind == "call" &&
          (e.callee == "bit_not" || e.callee == "bit_and" || e.callee == "bit_or" ||
           e.callee == "bit_xor")) {
        const auto floor = fields.find(items[0].name);
        if (floor != fields.end() && floor->second->min.value_or(0) >= 0 &&
            floor->second->max.value_or(0) <= 9)
          continue;
      }
      const auto literal = core::validation_literal(e, constants);
      const auto& checked = literal ? *literal : e;
      auto bounds = core::integer_bounds(checked, constants, fields);
      if (!bounds)
        bounds = finite_display_bounds(checked, constants, fields, item.line);
      // The packer shifts the preceding fields by a power of ten and adds
      // this field. Even an implicit width requires unsigned integer digits.
      if (const auto number = core::numeric_value_of_expression(checked, constants)) {
        if (!std::isfinite(*number) || *number < 0 || std::trunc(*number) != *number)
          throw ParseError("Display value '" + item.name + "' must be a nonnegative integer",
                           item.line);
        if (item.width && *number >= std::pow(10, *item.width))
          throw ParseError("Display value '" + item.name + "' does not fit in " +
                               std::to_string(*item.width) + " unsigned digits",
                           item.line);
      } else if (!bounds && core::is_numeric_constant(e, constants)) {
        // A repeating quotient remains a constant even when it must run on
        // the calculator. It cannot supply an unsigned digit field.
        throw ParseError("Display value '" + item.name + "' must be a nonnegative integer",
                         item.line);
      }
      if (!bounds)
        continue;
      const auto magnitude = std::max(std::abs(bounds->first), std::abs(bounds->second));
      const int digits = static_cast<int>(std::to_string(magnitude).size());
      if (bounds->first < 0)
        throw ParseError("Display field '" + item.name + "' can be negative", item.line);
      if (item.width && digits > *item.width)
        throw ParseError("Display field '" + item.name + "' can exceed its width of " +
                             std::to_string(*item.width) + " digits",
                         item.line);
      // When every value fills the field both paddings print exactly the
      // same digits. Select the numeric path before reserving mask registers.
      if (&item != &items.front() && item.pad == "space" && item.width &&
          bounds->first >= static_cast<long long>(std::pow(10, *item.width - 1)))
        item.pad = "zero";
      if (!item.width && digits > 1 && (item.expr || constants.contains(item.name)))
        item.width = digits;
      if (items.size() == 1 && item.width && bounds->first == bounds->second &&
          item.expr && item.expr->kind == "number") {
        std::string text = std::to_string(bounds->first);
        if (item.pad == "zero")
          text.insert(0, static_cast<std::size_t>(*item.width - digits), '0');
        item = DisplayItem{.kind = "literal", .text = std::move(text), .line = item.line};
      }
    }
  }

  // The display packer reads simple fields after evaluating expressions.
  // Save earlier values that a later call could change, in source order.
  void display_items(std::vector<DisplayItem>& items, Statements& before) {
    std::set<std::string> modified;
    std::vector<bool> save(items.size());
    bool later_prelude = false;
    for (auto i = items.size(); i-- > 0;) {
      const auto& item = items[i];
      if (item.kind != "source")
        continue;
      if (!item.expr) {
        save[i] = modified.contains(item.name);
      } else {
        // A later snapshot or lifted test must not overtake this expression.
        save[i] = later_prelude && !core::expression_is_call_free(*item.expr);
        core::visit_variable_names(*item.expr, [&](const auto& name) {
          if (modified.contains(name))
            save[i] = true;
        });
        collect_writes(*item.expr, modified);
        later_prelude = later_prelude || contains_test(*item.expr) ||
                        core::expression_calls_any(*item.expr, effectful_functions_);
      }
      later_prelude = later_prelude || save[i];
    }
    for (std::size_t i = 0; i < items.size(); ++i) {
      auto& item = items[i];
      if (item.expr && needs_ordering(item.name)) {
        value(*item.expr, before, item.line);
        item.name = core::expression_source(*item.expr);
      }
      if (!save[i])
        continue;
      const auto name = temporary("packed", item.line);
      // Preserve the implicit decimal width of a counter.
      if (!item.expr && !item.width) {
        for (const auto& field : program_.state) {
          if (field.name == item.name && field.type == "counter") {
            auto& snapshot = program_.state.back();
            snapshot.type = field.type;
            snapshot.min = field.min;
            snapshot.max = field.max;
            break;
          }
        }
      }
      before.push_back(assign(name, item.name, item.line));
      item.name = name;
      item.expr.reset();
    }
  }

  // An update reads its destination before the RHS. Reuse ordinary binary
  // expression ordering when a lifted call could change that value.
  void compound(V2Statement& s, Statements& before) {
    const bool indexed = s.target->find('[') != std::string::npos;
    if (!indexed && s.kind == "v2_assign")
      return;
    auto target = indexed ? parse_expression(*s.target, s.line) : Expression{};
    std::set<std::string> modified;
    const bool may_write = !writes_.empty() && s.expr->find('(') != std::string::npos;
    const bool may_index = indexed && s.expr->find('[') != std::string::npos;
    bool indirect_rhs = false;
    if (may_write || may_index) {
      auto rhs = parse_expression(*s.expr, s.line);
      if (may_write)
        collect_writes(rhs, modified);
      // Two read-only addresses commute. Read the other element first
      // so the old destination and the store share one selector. Never
      // move a call or an input ahead of the destination read.
      if (s.kind == "v2_update" && (s.op == "+=" || s.op == "-=") && target.index &&
          target.index->kind == "identifier" && rhs.index && rhs.base == target.base &&
          rhs.field == target.field && !core::numeric_index_value(*rhs.index) &&
          core::expression_is_call_free(*rhs.index) &&
          core::expression_source(*rhs.index) != target.index->name) {
        capture(rhs, before, s.line);
        s.expr = rhs.name;
        return;
      }
      // A second indirect access can displace the old value in Y and reuse
      // the bank's address register. A plain assignment reading only its
      // own element can reuse that address, e.g. a[f(i)] = abs(a[f(i)]).
      if (may_index) {
        // A left operand saved by value() is already out of the way
        // before the update. Only accesses still in the RHS compete
        // with the destination for an address or a pending operand.
        const auto& remaining = rhs.left && rhs.right && needs_left_capture(*rhs.left, *rhs.right)
                                    ? *rhs.right : rhs;
        bool seen = false;
        core::visit_expression_nodes(remaining, [&](const Expression& node) {
          if (!node.index || core::numeric_index_value(*node.index))
            return;
          if (seen || s.kind == "v2_update" ||
              core::expression_source(node) != core::expression_source(target))
            indirect_rhs = true;
          seen = true;
        });
      }
    }
    const auto name = trim(s.target->substr(0, s.target->find('[')));
    const bool expand = s.op == "%=" || s.op == "^=" || s.op == "**=" ||
                        (s.kind == "v2_update" && (modified.contains(name) || indirect_rhs));
    if (indexed) {
      bool changed = false;
      if (target.index && !modified.empty())
        core::visit_variable_names(*target.index, [&](const auto& variable) {
          changed = changed || modified.contains(variable);
        });
      if (target.index &&
          (((expand || indirect_rhs) && target.index->kind != "identifier" &&
            target.index->kind != "number") ||
           changed || core::expression_calls_any(*target.index, observable_calls_))) {
        capture(*target.index, before, s.line);
        s.target = core::expression_source(target);
      }
    }
    if (!expand)
      return;
    s.kind = "v2_assign";
    const auto op = s.op == "**=" ? "^" : s.op->substr(0, 1);
    s.expr = *s.target + " " + op + " (" + *s.expr + ")";
    s.op.reset();
  }

  // A scaled test with a literal offset has exactly two possible values.
  // Fold those values separately, without distributing arithmetic over the
  // previous score (each MK-61 operation rounds independently).
  bool guarded_value(V2Statement& s, Statements& result) {
    const bool stop = s.kind == "v2_stop" && !s.items;
    const bool assign = s.kind == "v2_assign";
    if (!stop && !assign && (s.kind != "v2_update" || (s.op != "+=" && s.op != "-=")))
      return false;
    const auto& text = stop ? s.target : s.expr;
    if (!text || (!may_contain_test(*text) && text->find_first_of("<>=") == std::string::npos))
      return false;
    if (!stop) {
      if (!is_identifier_text(*s.target))
        return false;
      for (const auto& field : program_.state) {
        if (field.name == *s.target && (field.type == "cells" || field.type == "coord_list"))
          return false;
      }
    }

    auto formula = parse_expression(*text, s.line);
    const Expression* delta = &formula;
    const Expression* base = nullptr;
    if ((assign || stop) && formula.kind == "binary" && (formula.op == "+" || formula.op == "-")) {
      // Only commute a pure addition. An intervening call could modify the base.
      if (formula.op == "+" && formula.right->kind == "identifier" &&
          (stop || formula.right->name == *s.target))
        std::swap(formula.left, formula.right);
      if (formula.left->kind == "identifier" && (stop || formula.left->name == *s.target) &&
          core::expression_is_call_free(*formula.right)) {
        base = formula.left.get();
        delta = formula.right.get();
      }
    }
    const bool offset = delta->kind == "binary" && (delta->op == "+" || delta->op == "-") &&
                        delta->right->kind == "number";
    auto [test, amount] = split_literal_product(offset ? *delta->left : *delta);
    if (!logical(test) && !is_comparison_operator(test.op))
      return false;
    const bool update = !stop && (!assign || base);
    if (assign && base) {
      s.kind = "v2_update";
      s.op = formula.op + "=";
      s.expr = core::expression_source(*delta);
    }
    if (!logical(test)) {
      // Plain increments and stops already compare the costs of arithmetic
      // and branching in the emitter. Equality has a short sign/abs form.
      if ((!offset && (update || (stop && !base))) || test.op == "!=" || test.op == "==" ||
          !core::expression_is_call_free(test) || core::fold_numeric_constant(test, {}))
        return false;
    }
    std::string fallback = "0";
    if (offset) {
      const auto suffix = " " + delta->op + " " + core::expression_source(*delta->right);
      const auto yes = core::fold_numeric_constant(parse_expression(amount + suffix, s.line), {});
      const auto no = core::fold_numeric_constant(parse_expression("0" + suffix, s.line), {});
      if (!yes || !no)
        return false;
      amount = core::expression_source(*yes);
      fallback = core::expression_source(*no);
    }

    const auto action = [&](const std::string& value) {
      V2Statement branch = s;
      if (stop) {
        branch.target = value;
        if (base)
          branch.target = value == "0" ? base->name : base->name + " " + formula.op + " " + value;
      } else {
        branch.expr = value;
        if (update)
          normalize_update_sign(branch);
      }
      return branch;
    };
    auto guard = conditional_statement(condition(test, s.line), false, false);
    guard.then_body.push_back(action(amount));
    if (!update || fallback != "0") {
      guard.else_body.push_back(action(fallback));
      guard.has_else_body = true;
    }
    result.push_back(std::move(guard));
    return true;
  }

  Facts action(V2StatementPtr& statement) {
    if (!statement)
      return facts_;
    Statements actions;
    const auto line = statement->line;
    // Each match arm sees the incoming definitions, never a sibling's stores.
    auto incoming = facts_;
    lower(std::move(*statement), actions);
    std::swap(incoming, facts_);
    if (actions.size() == 1)
      *statement = std::move(actions.front());
    else
      *statement = V2Statement{.kind = "v2_block", .body = std::move(actions), .line = line};
    return incoming;
  }

  // Only computed labels need local control flow. Keep the compact dispatch
  // for ordinary matches, including the integer interval optimizer.
  void match(V2Statement& s, Statements& before) {
    bool ranges = false, ordered = false, mask_labels = false;
    auto selector = parse_expression(*s.expr, s.line);
    // Classify before capture: the temporary itself has no source definitions.
    const auto original_selector = selector;
    const bool mask_selector = mask(selector);
    const bool decimal_selector = mask_selector && decimal_mask(selector);
    const auto bit_test = [&](const Expression& label) {
      return mask_selector && mask(label) && !(decimal_selector && decimal_mask(label));
    };
    std::set<std::string> modified;
    for (const auto& branch : s.cases) {
      ranges |= !branch.ranges.empty();
      for (const auto& text : branch.values) {
        const auto label = parse_expression(text, branch.line);
        mask_labels |= bit_test(label) || mixed_equality(original_selector, label);
        ordered |= mask_labels;
        ordered |= contains_test(label) || core::expression_calls_any(label, observable_calls_);
        collect_writes(label, modified);
      }
    }
    if (!ranges && !ordered)
      return;

    // Read the selector once, before the first label can change it. A simple
    // read of an unaffected field can stay in its original register.
    const bool stable = (selector.kind == "identifier" && !modified.contains(selector.name)) ||
                        (selector.kind == "indexed" && !modified.contains(selector.base) &&
                         selector.index && selector.index->kind == "number");
    if (selector.kind != "number" && !stable)
      capture(selector, before, s.line);
    s.expr = core::expression_source(selector);
    if (!ordered)
      return;

    // A sole label always runs. Evaluate it after the selector and keep the
    // ordinary dispatch so identical arms can share their entire body.
    if (!mask_labels && !ranges && s.cases.size() == 1 && s.cases.front().values.size() == 1) {
      auto& branch = s.cases.front();
      auto& text = branch.values.front();
      auto label = parse_expression(text, branch.line);
      value(label, before, branch.line);
      if (core::expression_calls_any(label, observable_calls_))
        capture(label, before, branch.line);
      text = core::expression_source(label);
      return;
    }

    // Each label owns its prelude. Joining the labels with short-circuit OR
    // skips both calls and value materialization after the first match.
    const auto actions = [](V2StatementPtr& action) -> Statements {
      if (!action)
        return {};
      if (action->kind == "v2_block")
        return std::move(action->body);
      Statements body;
      body.push_back(std::move(*action));
      return body;
    };
    Statements rest = actions(s.otherwise);
    for (auto it = s.cases.rbegin(); it != s.cases.rend(); ++it) {
      auto& branch = *it;
      V2Statement tests{.kind = "v2_condition", .op = "||", .line = branch.line};
      auto range = branch.ranges.begin();
      for (std::size_t i = 0; i <= branch.values.size(); ++i) {
        while (range != branch.ranges.end() && range->before_value == i) {
          const auto bounds = *s.expr + " >= " + std::to_string(range->min) + " && " + *s.expr +
                              " <= " + std::to_string(range->max) + " && " + *s.expr + " % 1 == 0";
          tests.body.push_back(parse_condition(bounds, branch.line).value());
          ++range;
        }
        if (i == branch.values.size())
          break;
        auto label = parse_expression(branch.values[i], branch.line);
        V2Statement test{.kind = "v2_condition", .line = branch.line};
        auto lhs = selector;
        if (mixed_equality(original_selector, label))
          lower_mixed_equality(lhs, label, test.body, branch.line);
        else if (bit_test(label))
          compare_masks(lhs, label);
        value(lhs, test.body, branch.line);
        value(label, test.body, branch.line);
        // Only the very first label is mandatory. Expose its read to
        // bind_prompt before a pure selector temporary can overwrite X.
        if (&branch == &s.cases.front() && tests.body.empty() && !test.body.empty() &&
            test.body.front().kind == "v2_read") {
          auto& input = test.body.front();
          if (!input.expression_input && !before.empty() && input.target) {
            // Moving a read into x before a selector snapshot of x would
            // change the selector. Move just the input, never its store.
            const auto answer = temporary("packed", branch.line);
            before.push_back(V2Statement{.kind = "v2_read", .target = answer,
                                         .line = branch.line, .expression_input = true});
            input = assign(*input.target, answer, branch.line);
          } else {
            before.push_back(std::move(input));
            test.body.erase(test.body.begin());
          }
        }
        test.predicate = V2Predicate{.kind = "v2_compare",
                                     .left = core::expression_source(lhs),
                                     .op = "==",
                                     .right = core::expression_source(label)};
        tests.body.push_back(std::move(test));
      }
      auto condition = tests.body.size() == 1 ? std::move(tests.body.front()) : std::move(tests);
      auto guard = conditional_statement(std::move(condition), false, false);
      guard.then_body = actions(branch.action);
      guard.has_else_body = !rest.empty();
      guard.else_body = std::move(rest);
      rest.clear();
      rest.push_back(std::move(guard));
    }
    s = std::move(rest.front());
  }

  void lower(V2Statement s, Statements& result) {
    enter_flow(s);
    normalize_statement(s);
    track_store(s);
    if (s.kind == "v2_assign" || s.kind == "v2_update") {
      // Resolve an indexed destination once, before turning a boolean RHS
      // into branches. Neither branch may evaluate the index a second time.
      rewrite(*s.target, result, s.line);
      compound(s, result);
      if (s.kind == "v2_assign") {
        if (auto test = parse_condition(*s.expr, s.line, false)) {
          auto guard = conditional_statement(std::move(*test), false, false);
          guard.then_body.push_back(assign(*s.target, "1", s.line));
          guard.else_body.push_back(assign(*s.target, "0", s.line));
          guard.has_else_body = true;
          s = std::move(guard);
        }
      }
    }
    if (guarded_value(s, result))
      return;
    follow_flow(s, [&](Statements& body) { statements(body); });
    Statements before;
    if (s.predicate) {
      auto& p = *s.predicate;
      if (p.op == "==" || p.op == "!=") {
        auto left = parse_expression(p.left, s.line);
        auto right = parse_expression(p.right, s.line);
        if (mixed_equality(left, right) && !monotone_mask_update(result, left, right, s.line)) {
          lower_mixed_equality(left, right, before, s.line, true);
          p.left = core::expression_source(left);
          p.right = core::expression_source(right);
        }
      }
      rewrite(p.left, before, s.line);
      if (needs_ordering(p.right)) {
        auto left = parse_expression(p.left, s.line);
        auto right = parse_expression(p.right, s.line);
        const bool had_test = contains_test(right);
        if (had_test || core::expression_calls_any(right, effectful_functions_)) {
          const auto start = before.size();
          preserve_left(left, right, before, s.line);
          if (before.size() != start)
            p.left = core::expression_source(left);
          const auto saved = before.size();
          value(right, before, s.line);
          // Keep the original range syntax (e.g. random(0..1)) unless we
          // actually lifted part of this operand into the prelude.
          if (had_test || before.size() != saved)
            p.right = core::expression_source(right);
        }
      }
      rewrite(p.item, before, s.line);
      if (!before.empty() && s.kind == "v2_condition") {
        s.body = std::move(before);
      } else if (!before.empty() && s.kind == "v2_while") {
        s.kind = "v2_logical_while";
        s.then_body = std::move(s.body);
        s.body.clear();
        s.body.push_back(V2Statement{.kind = "v2_condition",
                                     .predicate = std::move(s.predicate),
                                     .body = std::move(before),
                                     .line = s.line});
        s.predicate.reset();
      }
    }
    if (s.target && s.kind != "v2_update" && s.kind != "v2_assign")
      rewrite(*s.target, before, s.line);
    if (s.expr)
      rewrite(*s.expr, before, s.line, s.kind == "v2_assign" && is_identifier_text(*s.target));
    // The bank has a single physical address register. A different
    // lookup (including one in a callee) can overwrite it. compound()
    // already snapshots a mutable or effectful destination subscript.
    // Complete a competing RHS before preparing the final address.
    if (s.kind == "v2_assign" && s.target && s.expr && s.target->find('[') != std::string::npos &&
        s.expr->find_first_of("[(") != std::string::npos) {
      const auto target = parse_expression(*s.target, s.line);
      if (target.index && !core::numeric_index_value(*target.index)) {
        auto rhs = parse_expression(*s.expr, s.line);
        bool competing = false;
        const auto key = core::bank_member_key(target.base, target.field);
        core::visit_expression_nodes(rhs, [&](const Expression& node) {
          if (node.kind == "call") {
            const auto used = bank_accesses_.find(node.callee);
            competing |= used != bank_accesses_.end() && used->second.contains(key);
          }
          if (node.index && node.base == target.base && node.field == target.field &&
              !core::numeric_index_value(*node.index) &&
              core::expression_source(*node.index) != core::expression_source(*target.index))
            competing = true;
        });
        if (competing) {
          capture(rhs, before, s.line);
          s.expr = rhs.name;
        }
      }
    }
    if (s.kind == "v2_match") {
      auto joined = action(s.otherwise);
      for (auto& branch : s.cases)
        joined.intersect(action(branch.action));
      match(s, before);
      facts_ = std::move(joined);
    }
    if (std::any_of(s.args.begin(), s.args.end(),
                    [&](const auto& arg) { return needs_ordering(arg); })) {
      std::vector<Expression> args;
      for (const auto& arg : s.args)
        args.push_back(parse_expression(arg, s.line));
      const auto start = before.size();
      const bool had_test = std::any_of(args.begin(), args.end(), contains_test);
      arguments(args, before, s.line);
      if (had_test || before.size() != start)
        for (std::size_t i = 0; i < args.size(); ++i)
          s.args[i] = core::expression_source(args[i]);
    }
    // takes is an argument list. Evaluate effects in source order before
    // arranging the results in physical T,Z,Y,X order, including snapshots
    // of fields a later argument can modify.
    if (!s.inputs.empty()) {
      std::vector<Expression> args;
      for (const auto& input : s.inputs)
        args.push_back(parse_expression(input.expr, input.line));
      arguments(args, before, s.line, {}, true);
      for (std::size_t i = 0; i < args.size(); ++i)
        s.inputs[i].expr = core::expression_source(args[i]);
    }
    if (s.items)
      display_items(*s.items, before);
    for (auto& prelude : before)
      result.push_back(std::move(prelude));
    result.push_back(std::move(s));
  }

  // A prelude belongs to one source statement. A pure snapshot (for
  // example an earlier display field) must not use X ahead of the first
  // unconditional read. A guarded read has a separate stop if it executes.
  // Keep the original answer when that arm is skipped, otherwise request
  // a fresh answer for the unconditional read on the taken path.
  void bind_prompt(Statements& next, std::size_t start) {
    if (!start || next.size() <= start + 1 || !core::ends_in_prompt(&program_, next[start - 1]))
      return;
    std::size_t at = start;
    std::vector<V2Statement*> guarded;
    for (; at < next.size(); ++at) {
      auto& step = next[at];
      if (step.kind == "v2_read" && step.expression_input)
        break;
      if (step.kind == "v2_assign" && step.target && step.target->starts_with("__mkpro_value_") &&
          step.expr && !core::expression_calls_any(parse_expression(*step.expr, step.line),
                                                   effectful_functions_))
        continue;
      if (step.kind == "v2_if" && step.predicate && step.then_body.size() == 1 &&
          step.else_body.size() == 1 && step.then_body.front().target &&
          step.then_body.front().target->starts_with("__mkpro_value_") &&
          step.then_body.front().target == step.else_body.front().target) {
        bool pure = true;
        visit_calls(step, [&](const auto& name, const auto&) {
          pure &= !effectful_functions_.contains(name);
        });
        if (pure)
          continue;
      }
      if (step.kind != "v2_logical_if" || step.body.size() != 1)
        return;
      auto* first = &step.body.front();
      while (!first->predicate && !first->body.empty())
        first = &first->body.front();
      if (!first->body.empty()) {
        // Only the leftmost predicate is mandatory. Extract its private
        // answer before a pure match selector or argument snapshot.
        auto& prelude = first->body;
        if (at == start || !guarded.empty() || prelude.front().kind != "v2_read" ||
            !prelude.front().expression_input)
          return;
        auto input = std::move(prelude.front());
        prelude.erase(prelude.begin());
        next.insert(next.begin() + static_cast<std::ptrdiff_t>(at), std::move(input));
        break;
      }
      // A decisive, immutable first operand skips every guarded effect.
      // Let the answer go directly to the next read, without a flag.
      const auto& group = step.body.front();
      if ((group.op == "&&" || group.op == "||") && !group.body.empty() &&
          first == &group.body.front() &&
          known_condition(*first, index_constants_) == (group.op == "||"))
        continue;
      visit_statements(step.body, [&](V2Statement& test) {
        if (test.kind != "v2_condition" || !test.predicate)
          return;
        // A guarded call may consume the prompt via a store or an input
        // inside its body. A skipped call leaves the previous answer live.
        bool consumes = std::ranges::any_of(test.body, [](const auto& s) {
          return s.kind == "v2_read";
        });
        visit_calls(test, [&](const auto& name, const auto&) {
          consumes |= user_functions_.contains(name) && effectful_functions_.contains(name);
        });
        if (consumes)
          guarded.push_back(&test);
      });
    }
    if (at == start || at == next.size())
      return;
    const auto first = next.begin() + static_cast<std::ptrdiff_t>(start);
    if (guarded.empty()) {
      const auto read = next.begin() + static_cast<std::ptrdiff_t>(at);
      std::rotate(first, read, read + 1);
      return;
    }
    const int line = next[at].line;
    const auto used = temporary("flag", line);
    // Visit children before growing a parent's vector of statements.
    std::ranges::reverse(guarded);
    for (auto* test : guarded)
      test->body.insert(test->body.begin(), assign(used, "1", line));
    auto input = next[at];
    next[at] = V2Statement{.kind = "v2_if",
                           .predicate = V2Predicate{.kind = "v2_compare", .left = used,
                                                    .op = "!=", .right = "0"},
                           .then_body = {input}, .line = line};
    next.insert(first, {input, assign(used, "0", line)});
  }

  // On a 2 by 2 board every pair of distinct cells is adjacent and
  // collinear. For a terminal query on a freshly constructed set of at
  // most two marks, the original coordinates suffice. Never replay a
  // coordinate expression, or eliminate a set observed by another call.
  void simplify_small_board_query() {
    auto& body = program_.body;
    if (program_.boards.empty() || body.size() < 2)
      return;
    auto& stop = body.back();
    if (stop.kind != "v2_stop" || stop.items || !stop.target)
      return;
    auto output = parse_expression(*stop.target, stop.line);
    Expression* found = nullptr;
    bool safe = true;
    core::visit_expression_nodes(output, [&](Expression& node) {
      if (node.op == "in" && node.left && node.right) {
        safe &= !found;
        found = &node;
        return;
      }
      if (node.kind != "call")
        return;
      if (found || (node.callee != "line_count" && node.callee != "neighbor_count"))
        safe = false;
      found = &node;
    });
    if (!safe || !found)
      return;
    auto& query = *found;
    const bool membership = query.op == "in";
    if (!membership && (user_functions_.contains(query.callee) || query.args.size() != 2))
      return;
    const auto& cells = membership ? *query.right : query.args[0];
    const auto& probe = membership ? *query.left : query.args[1];
    if (cells.kind != "identifier" || probe.kind != "identifier")
      return;
    const auto& set = cells.name;
    const auto& point = probe.name;
    const auto field = std::ranges::find(program_.state, set, &V2StateField::name);
    if (field == program_.state.end() || field->type != "cells" || !field->domain ||
        field->initial != "0" || field->bank)
      return;
    const auto board = std::ranges::find(program_.boards, *field->domain, &V2Board::name);
    // Keep an invalid board live until the backend can diagnose its
    // coordinate encoding, even for an obviously empty set.
    if (board == program_.boards.end() ||
        (board->width > 1 && board->height > 1 &&
         (board->x_min < 0 || board->y_min < 0 || board->x_max > 9 || board->y_max > 9)))
      return;
    const auto coordinate = [&](const std::string& name) {
      auto f = std::ranges::find(program_.state, name, &V2StateField::name);
      return f != program_.state.end() && f->type == "coord" && !f->bank &&
             f->domain == field->domain;
    };
    if (!coordinate(point))
      return;
    auto first = body.end() - 1;
    while (first != body.begin() && (first - 1)->target == set)
      --first;
    // Replay set updates in source order. Distinct coordinate names
    // can alias, so a deletion is conclusive only for the sole mark.
    std::vector<std::string> marks;
    for (auto it = first; it != body.end() - 1; ++it) {
      if (it->kind != "v2_update" || !it->expr || !coordinate(*it->expr))
        return;
      if (it->op == "-=") {
        if (std::ranges::any_of(marks, [&](const auto& name) { return name != *it->expr; }))
          return;
        marks.clear();
      } else if (it->op == "+=") {
        if (std::ranges::find(marks, *it->expr) == marks.end())
          marks.push_back(*it->expr);
        if (marks.size() > 2)
          return;
      } else {
        return;
      }
    }
    if (!std::all_of(body.begin(), first, [&](const V2Statement& prior) {
          return prior.kind == "v2_read" && prior.target && *prior.target != set;
        }))
      return;
    int references = 0;
    core::visit_variable_names(output, [&](const auto& name) { references += name == set; });
    if (references != 1)
      return;
    std::string replacement = "0";
    if (!marks.empty()) {
      if (membership || board->width != 2 || board->height != 2)
        return;
      const auto& a = marks.back();
      const auto& b = marks.front();
      const bool line = query.callee == "line_count";
      if (a == b)
        replacement = line ? "1" : a + " != " + point;
      else if (line)
        replacement = "1 + (" + a + " != " + b + " && (" + point + " == " + a + " || " +
                      point + " == " + b + "))";
      else
        replacement = "(" + a + " != " + point + ") + (" + b + " != " + point + " && " +
                      a + " != " + b + ")";
    }
    query = parse_expression(replacement, stop.line);
    stop.target = core::expression_source(output);
    body.erase(first, body.end() - 1);
  }

  void statements(Statements& body) {
    if (body.empty())
      return;
    Statements next;
    next.reserve(body.size());
    for (auto& statement : body) {
      const auto start = next.size();
      lower(std::move(statement), next);
      bind_prompt(next, start);
    }
    // A logical value such as !read() owns its input in the first
    // predicate's prelude. Only that leftmost test always executes.
    // Expose the stop to pause/read fusion without moving guarded inputs
    // or pulling reads out of loops.
    for (std::size_t i = 1; i < next.size(); ++i) {
      const auto& previous = next[i - 1].kind;
      if ((previous != "v2_show" && previous != "v2_invoke" && previous != "v2_if" &&
           previous != "v2_logical_if" && previous != "v2_match" && previous != "v2_block") ||
          next[i].kind != "v2_logical_if" || next[i].body.empty())
        continue;
      auto* test = &next[i].body.front();
      while (!test->predicate && !test->body.empty())
        test = &test->body.front();
      if (!test->predicate || test->body.empty() || test->body.front().kind != "v2_read")
        continue;
      auto input = std::move(test->body.front());
      test->body.erase(test->body.begin());
      next.insert(next.begin() + static_cast<std::ptrdiff_t>(i), std::move(input));
      ++i;
    }
    // Record the boundary before dead stores and constant branches disappear.
    // A subsequent pass can split two statements, but cannot create a new
    // prompt merely by removing an intervening operation.
    for (std::size_t i = 1; i < next.size(); ++i) {
      auto& input = next[i];
      if (input.kind == "v2_read" || (input.kind == "v2_assign" && input.expr &&
                                      input.expr->find("read(") != std::string::npos))
        input.prompt_barrier = !core::ends_in_prompt(&program_, next[i - 1]);
    }
    body = std::move(next);
  }

public:
  ValueExpressions(V2Program& program, const std::vector<SourceLine>& lines)
      : program_(program), lines_(lines) {}

  void run(const std::map<std::string, Expression>& constants,
           const std::map<std::string, std::string>& source_names, const SourceCheck& check) {
    writes_ = bind_parameters(program_, lines_, source_names, bank_accesses_);
    for (const auto& rule : program_.rules)
      observable_calls_.insert(rule.name);
    user_functions_ = observable_calls_;
    bind_state_banks(program_, constants, observable_calls_);
    if (check)
      check(program_);
    // Neither compile-time constants nor the standalone installer can call
    // a program routine, even when it happens to share a builtin's name.
    const auto check_initializer = [&](const std::string& text, int line) {
      if (!observable_calls_.empty() && text.find('(') != std::string::npos &&
          core::expression_calls_any(parse_expression(text, line), observable_calls_))
        throw ParseError("A const or state initializer cannot call a user function", line);
    };
    for (const auto& constant : program_.consts)
      check_initializer(constant.expr, constant.line);
    // Validate only known constants, before boolean lowering creates synthetic
    // assignments. Runtime values remain the program's responsibility.
    const auto check_value = [&](const V2StateField& field, const std::string& text, int line,
                                 const core::BoundedFields* ranges = nullptr,
                                 const std::map<std::string, Expression>* at = nullptr) {
      if ((field.type != "counter" && field.type != "flag") || text.starts_with("stack."))
        return;
      const auto expr = known_formula(parse_expression(text, line));
      if (core::expression_calls_any(expr, observable_calls_))
        return;
      const int min = field.min.value_or(0);
      const int max = field.max.value_or(1);
      const auto& values = at ? *at : constants;
      const auto range = ranges ? core::integer_bounds(expr, values, *ranges) : std::nullopt;
      if (invalid_static_integer(expr, values, min, max) ||
          (range && (range->first > max || range->second < min)))
        throw ParseError(field.type + " '" + core::state_bank_key(field) +
                             "' requires an integer in " + std::to_string(min) + ".." +
                             std::to_string(max) + ", got '" + text + "'",
                         line);
    };
    // Initializers see earlier startup values, regardless of later writes in
    // main. Substitute only proved literals. In particular never duplicate
    // a draw, or read the startup stack a second time.
    std::set<std::string> scalars, initialized;
    std::map<std::string, Expression> initial_literals;
    std::map<std::string, const V2StateField*> banks;
    for (const auto& field : program_.state)
      if (field.bank)
        banks.emplace(core::state_bank_key(field), &field);
      else if (field.type == "packed" || field.type == "counter" ||
               field.type == "flag" || field.type == "coord")
        scalars.insert(field.name);
    std::map<std::string, const V2StateField*> bounded;
    for (auto& field : program_.state) {
      if (field.type == "counter" || field.type == "flag")
        bounded.emplace(core::state_bank_key(field), &field);
      bool changed = false;
      std::vector<std::string> items;
      visit_field_initializers(field, [&](const std::string& item) {
        items.push_back(item);
        if (item.starts_with("stack."))
          return;
        check_initializer(item, field.line);
        auto expr = parse_expression(item, field.line);
        bool substituted = false;
        core::visit_expression_nodes(expr, [&](Expression& node) {
          if (node.kind == "indexed" && node.index) {
            const auto key = core::bank_member_key(node.base, node.field);
            if (!banks.contains(key) || !initialized.contains(banks.at(key)->name))
              throw ParseError("Initializer for '" + field.name + "' requires an earlier initial "
                               "value for '" + key + "'", field.line);
            const auto index = core::validation_literal(*node.index, constants);
            const auto slot = index ? core::numeric_index_value(*index) : std::nullopt;
            if (!slot)
              throw ParseError("Initializer index for '" + key + "' must be constant", field.line);
            const auto& bank = *banks.at(key);
            const auto literal = initial_literals.find(
                bank.initial && bank.initial->starts_with('[')
                    ? core::state_bank_element_name(bank, *slot) : bank.name);
            if (literal != initial_literals.end())
              node = literal->second;
            else
              node.index = std::make_shared<Expression>(
                  parse_expression(std::to_string(*slot), field.line));
            substituted = true;
            return;
          }
          if (node.kind != "identifier" || !scalars.contains(node.name))
            return;
          if (!initialized.contains(node.name))
            throw ParseError("Initializer for '" + field.name + "' requires an earlier initial "
                             "value for '" + node.name + "'", field.line);
          if (auto it = initial_literals.find(node.name); it != initial_literals.end()) {
            node = it->second;
            substituted = true;
          }
        });
        if (substituted) {
          core::visit_expression_nodes(expr, [&](const Expression& node) {
            validate_position(node, field.line, user_functions_, [&](const Expression& pos,
                                                                      int low, int high) {
              return invalid_static_integer(pos, constants, low, high);
            });
          });
          items.back() = core::expression_source(expr);
          changed = true;
        }
        check_value(field, items.back(), field.line);
        if (field.bank || scalars.contains(field.name)) {
          if (auto value = core::fold_numeric_constant(expr, constants)) {
            const auto key = field.bank && field.initial->starts_with('[')
                ? core::state_bank_element_name(field, field.bank->min +
                                                       static_cast<int>(items.size() - 1))
                : field.name;
            initial_literals.emplace(key, std::move(*value));
          }
        }
      });
      if (changed) {
        if (field.initial->starts_with('[')) {
          std::string list = "[";
          for (const auto& item : items)
            list += (list.size() == 1 ? "" : ", ") + item;
          field.initial = list + "]";
        } else {
          field.initial = items.front();
        }
      }
      if (field.initial || field.initial_stack)
        initialized.insert(field.name);
    }
    // Keep read-only initializers separate from declaration ranges. An
    // update can cross a counter boundary before the program resets it.
    auto index_bounds = bounded;
    auto fixed_banks = banks;
    index_constants_ = constants;
    for (const auto& [name, value] : initial_literals)
      if (scalars.contains(name))
        index_constants_.emplace(name, value);
    // A write that can never execute cannot invalidate a startup value.
    // Follow calls from the entry point, using the same reachability rules
    // as loop invariants. Collect scalar kills before resolving subscripts.
    named_constants_ = constants;
    std::map<std::string, const V2Rule*> unvisited;
    for (const auto& rule : program_.rules) {
      unvisited.emplace(rule.name, &rule);
      for (const auto& formal : rule.params)
        index_constants_.erase(formal);
    }
    const auto entry_values = index_constants_;
    std::vector<Expression> indexed_writes;
    const auto writes = [&](const V2Statement& s, const auto& self) -> void {
      visit_writes(s, [&](const std::string& target) {
        index_constants_.erase(target);
        if (target.find('[') != std::string::npos)
          indexed_writes.push_back(parse_expression(target, s.line));
        if (s.kind == "v2_update" || !s.outputs.empty())
          index_bounds.erase(target);
      });
      if (!unvisited.empty())
        visit_calls(s, [&](const std::string& name, const auto&) {
          auto rule = unvisited.extract(name);
          if (!rule.empty())
            visit_reachable(rule.mapped()->body, [&](const auto& step) { self(step, self); });
        });
    };
    visit_reachable(program_.body, [&](const auto& step) { writes(step, writes); });
    for (const auto& [key, field] : fixed_banks) {
      if (!field->initial)
        continue;
      for (long long slot = field->bank->min; slot <= field->bank->max; ++slot) {
        const auto name = field->initial->starts_with('[')
            ? core::state_bank_element_name(*field, static_cast<int>(slot)) : field->name;
        const auto address = key + "[" + std::to_string(slot) + "]";
        if (const auto known = initial_literals.find(name);
            known != initial_literals.end())
          fixed_slots_.emplace(address, known->second);
      }
    }
    // Resolve indices against incoming values before invalidating a bank.
    // Revisit each write when a dependency was killed: an initially exact
    // subscript can become dynamic through a later write or another call.
    std::size_t old_count;
    do {
      old_count = fixed_slots_.size();
      for (auto location : indexed_writes) {
        if (!location.index)
          continue;
        location.index = std::make_shared<Expression>(known_formula(*location.index));
        if (const auto slot = storage_key(location); !slot.empty()) {
          fixed_slots_.erase(slot);
        } else {
          const auto prefix = core::bank_member_key(location.base, location.field) + "[";
          std::erase_if(fixed_slots_, [&](const auto& pair) { return pair.first.starts_with(prefix); });
        }
      }
    } while (old_count != fixed_slots_.size());
    // Each environment records values reaching this evaluation point.
    // Keep distinct arms until a use has been checked on *all* live paths.
    // If a join becomes large, retain only the common facts.
    using Values = std::map<std::string, Expression>;
    using Paths = std::vector<Values>;
    const auto join = [&](Paths& paths, Paths more) {
      for (auto& path : more)
        paths.push_back(std::move(path));
      if (paths.size() <= 8)
        return;
      auto common = std::move(paths.front());
      for (std::size_t n = 1; n < paths.size(); ++n)
        std::erase_if(common, [&](const auto& pair) {
          const auto it = paths[n].find(pair.first);
          return it == paths[n].end() ||
                 core::expression_source(it->second) != core::expression_source(pair.second);
        });
      paths = {std::move(common)};
    };
    const auto kill = [&](Paths& paths, const std::string& name) {
      if (!index_constants_.contains(name))
        for (auto& values : paths)
          values.erase(name);
    };
    const auto forget_call = [&](Paths& paths, const std::string& name) {
      if (const auto it = writes_.find(name); it != writes_.end())
        for (const auto& target : it->second)
          kill(paths, target);
    };
    const auto evaluate = [&](const Expression& node, int line, Paths& paths,
                              const auto& self) -> void {
      for (const auto* part : {&node.index, &node.expr, &node.left})
        if (*part)
          self(**part, line, paths, self);
      if (node.right) {
        if ((node.op == "&&" || node.op == "||") && node.left) {
          const auto lhs = known_formula(*node.left);
          Paths taken, skipped;
          for (const auto& env : paths) {
            const auto v = core::validation_literal(lhs, env);
            const auto n = v ? core::numeric_value_of_expression(*v, env) : std::nullopt;
            if (!n || (*n != 0) == (node.op == "||"))
              skipped.push_back(env);
            if (!n || (*n != 0) != (node.op == "||"))
              taken.push_back(env);
          }
          if (!taken.empty())
            self(*node.right, line, taken, self);
          join(taken, std::move(skipped));
          paths = std::move(taken);
        } else {
          self(*node.right, line, paths, self);
        }
      }
      for (const auto& arg : node.args)
        self(arg, line, paths, self);
      // Effects of a call occur after its arguments. In particular a
      // call in the RHS cannot change a preceding address calculation.
      if (node.kind == "call")
        forget_call(paths, node.callee);
      const auto outside = [&](const Expression& pos, int low, int high) {
        const auto index = known_formula(pos);
        if (core::expression_calls_any(index, user_functions_))
          return false;
        return std::ranges::all_of(paths, [&](const auto& values) {
          const auto range = core::integer_bounds(index, values, index_bounds);
          return invalid_static_integer(index, values, low, high) ||
                 (range && (range->first > high || range->second < low));
        });
      };
      validate_position(node, line, user_functions_, outside);
      if (node.kind != "indexed" || !node.index)
        return;
      const auto key = core::bank_member_key(node.base, node.field);
      if (const auto it = banks.find(key); it != banks.end()) {
        const auto& bank = *it->second->bank;
        if (outside(*node.index, bank.min, bank.max))
          throw ParseError("Index '" + core::expression_source(*node.index) + "' for '" +
                               key + "' must be an integer in " + std::to_string(bank.min) +
                               ".." + std::to_string(bank.max), line);
      }
    };
    const auto check_block = [&](std::span<V2Statement> body, Paths paths,
                                 const auto& self) -> Paths {
      for (auto& s : body) {
        const bool unreachable = paths.empty();
        if (unreachable)
          paths = {index_constants_};
        const bool loop = loop_statement(s);
        const bool empty = loop && std::ranges::all_of(paths, [&](const auto& values) {
          return known_condition(s, values) == false;
        });
        // Loop-carried values cannot use the first iteration's constants.
        // On a proved zero-trip loop only the header is evaluated.
        if (loop && !empty)
          paths = {index_constants_};
        core::visit_statement_expressions(s, [&](const std::string& text, int line) {
          if (text.find_first_of("[(") != std::string::npos)
            evaluate(parse_expression(text, line), line, paths, evaluate);
        });
        if (s.items)
          resolve_display_fields(*s.items, constants, bounded);
        if (s.kind == "v2_assign" && s.target && s.expr) {
          auto key = *s.target;
          if (key.find('[') != std::string::npos) {
            const auto target = parse_expression(key, s.line);
            key = core::bank_member_key(target.base, target.field);
          }
          if (const auto it = bounded.find(key); it != bounded.end()) {
            // Counters can cross their limits during rollover.
            const auto& env = it->second->type == "flag" && paths.size() == 1
                                  ? paths.front() : index_constants_;
            check_value(*it->second, *s.expr, s.line, &index_bounds, &env);
          }
        }
        if (s.kind == "v2_invoke" && s.name) {
          forget_call(paths, *s.name);
          // A scalar store at a straight-line procedure exit establishes
          // its value even when there was no known value at the call site.
          const auto rule = std::ranges::find(program_.rules, *s.name, &V2Rule::name);
          if (rule != program_.rules.end() && rule->body.size() == 1 && rule->params.empty()) {
            const auto& store = rule->body.front();
            if (store.kind == "v2_assign" && store.target && store.expr &&
                scalars.contains(*store.target)) {
              if (auto literal = core::validation_literal(
                      known_formula(parse_expression(*store.expr, store.line)), index_constants_))
                for (auto& env : paths)
                  env[*store.target] = *literal;
            }
          }
        }
        if (s.target && scalars.contains(*s.target) && s.expr &&
            (s.kind == "v2_assign" || s.kind == "v2_update")) {
          auto rhs = known_formula(parse_expression(*s.expr, s.line));
          if (s.kind == "v2_update")
            rhs = core::emit::binary_expression(Expression{.kind = "identifier", .name = *s.target},
                                                 s.op->substr(0, 1), rhs);
          for (auto& env : paths) {
            auto assigned = core::expression_calls_any(rhs, user_functions_)
                                ? std::nullopt : core::validation_literal(rhs, env);
            if (assigned)
              env[*s.target] = *assigned;
            else
              env.erase(*s.target);
          }
        } else {
          visit_writes(s, [&](const auto& target) { kill(paths, target); });
        }
        if (s.kind == "v2_if") {
          Paths yes, no;
          for (const auto& env : paths) {
            const auto test = known_condition(s, env);
            if (test != false)
              yes.push_back(env);
            if (test != true)
              no.push_back(env);
          }
          paths = self(s.then_body, std::move(yes), self);
          join(paths, self(s.else_body, std::move(no), self));
        } else if (s.kind == "v2_block") {
          paths = self(s.body, std::move(paths), self);
        } else if (!s.body.empty() || !s.cases.empty() || !s.then_body.empty() ||
                   !s.else_body.empty() || s.otherwise) {
          for (auto* nested : {&s.body, &s.then_body, &s.else_body})
            self(*nested, Paths{index_constants_}, self);
          for (auto& branch : s.cases)
            if (branch.action)
              self({branch.action.get(), 1}, Paths{index_constants_}, self);
          if (s.otherwise)
            self({s.otherwise.get(), 1}, Paths{index_constants_}, self);
          if (!empty)
            visit_reachable({&s, 1}, [&](const auto& step) {
              visit_calls(step, [&](const auto& name, const auto&) { forget_call(paths, name); });
              visit_writes(step, [&](const auto& name) { kill(paths, name); });
            });
        }
        if (unreachable || s.is_loop_transfer() || s.kind == "v2_return" || s.kind == "v2_stop")
          paths.clear();
      }
      return paths;
    };
    check_block(program_.body, Paths{entry_values}, check_block);
    for (auto& rule : program_.rules)
      check_block(rule.body, Paths{index_constants_}, check_block);

    observable_calls_.insert({"random", "read", "entered"});
    // Prove purity from leaves towards callers. Test the original body:
    // even an unused argument can read input or advance the generator.
    effectful_functions_ = observable_calls_;
    std::size_t unresolved;
    do {
      unresolved = effectful_functions_.size();
      for (const auto& rule : program_.rules) {
        if (effectful_functions_.contains(rule.name) && rule.body.size() == 1 &&
            rule.body.front().kind == "v2_return" && rule.body.front().expr &&
            !core::expression_calls_any(parse_expression(*rule.body.front().expr, rule.line),
                                        effectful_functions_))
          effectful_functions_.erase(rule.name);
      }
    } while (unresolved != effectful_functions_.size());
    prepare_operations(constants);
    simplify_small_board_query();
    statements(program_.body);
    for (auto& rule : program_.rules) {
      facts_ = {};
      if (const auto it = entry_masks_.find(rule.name); it != entry_masks_.end())
        facts_.masks = it->second;
      scope_ = &rule;
      statements(rule.body);
    }
  }
};

void expand_score_calls(V2Program& program);

class Parser {
public:
  Parser(std::string source, ParseOptions options, const SourceCheck& check)
      : lines_(normalize_source(source)), options_(options), check_(check) {
    bind_language_calls(source);
  }

  ProgramAst parse_program() {
    std::optional<std::string> reference;
    std::optional<FeatureProfile> feature_profile;
    std::optional<V2Program> v2;

    while (!done()) {
      const SourceLine line = peek();
      if (line.text == "}")
        throw ParseError("Unexpected closing brace", line.line);
      if (starts_with(line.text, "reference ")) {
        reference = trim(line.text.substr(std::string("reference ").size()));
        ++index_;
        continue;
      }
      if (starts_with(line.text, "feature ")) {
        const std::string value = trim(line.text.substr(std::string("feature ").size()));
        const std::optional<FeatureProfile> parsed = parse_feature_profile(value);
        if (!parsed.has_value()) {
          throw ParseError("Unknown feature profile '" + value +
                               "'; expected 'feature mk61' or 'feature mk61s-mini-expand'",
                           line.line);
        }
        if (feature_profile.has_value() && *feature_profile != *parsed) {
          throw ParseError("Conflicting feature profile declaration", line.line);
        }
        feature_profile = *parsed;
        ++index_;
        continue;
      }
      if (starts_with(line.text, "program ")) {
        if (v2.has_value())
          throw ParseError("Only one program block is supported", line.line);
        v2 = parse_v2_program();
        continue;
      }
      throw ParseError("Unexpected top-level line '" + line.text + "'", line.line);
    }

    if (!v2.has_value())
      throw ParseError("Program must contain one V2 program block", 1);
    ProgramAst program;
    program.reference = reference;
    program.feature_profile = feature_profile;
    program.states = lower_v2_states(*v2);
    program.v2 = std::move(v2);
    return program;
  }

private:
  int integer_bound(const std::string& token, int line) const {
    const auto name = token.starts_with('-') || token.starts_with('+') ? token.substr(1) : token;
    int value = 0;
    const auto end = name.data() + name.size();
    const auto parsed = std::from_chars(name.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || value < 0) {
      const auto it = constants_.find(name);
      if (it == constants_.end())
        throw ParseError("Expected an integer constant, got '" + token + "'", line);
      const auto number = core::numeric_value_of_expression(it->second, constants_);
      if (!number || std::trunc(*number) != *number ||
          std::abs(*number) > std::numeric_limits<int>::max())
        throw ParseError("Bound '" + token + "' must be an integer in range", line);
      value = static_cast<int>(*number);
    }
    return token.starts_with('-') ? -value : value;
  }

  // Integer intervals are disjoint, so only the preceding and the next
  // interval can conflict. A fractional label never belongs to an integer range.
  struct MatchLabels {
    std::map<double, std::pair<double, int>> integers;
    std::map<double, int> fractions;
    std::map<std::string, int> unresolved;

    [[noreturn]] static void duplicate(const std::string& text, int line, int first) {
      throw ParseError("Duplicate match value '" + text + "' (first used on line " +
                           std::to_string(first) + ")",
                       line);
    }

    void add(double low, double high, const std::string& text, int line) {
      if (std::trunc(low) != low) {
        const auto [first, fresh] = fractions.emplace(low, line);
        if (!fresh)
          duplicate(text, line, first->second);
        return;
      }
      const auto next = integers.lower_bound(low);
      if (next != integers.begin() && std::prev(next)->second.first >= low)
        duplicate(text, line, std::prev(next)->second.second);
      if (next != integers.end() && next->first <= high)
        duplicate(text, line, next->second.second);
      integers.emplace_hint(next, low, std::pair{high, line});
    }
  };

  // Check a single canonical form after public macros have been expanded.
  // Keep the original label lines, including overlaps with integer intervals.
  void validate_match_labels(const V2Statement& statement, const V2Program& program,
                             const std::set<std::string>& functions) const {
    if (statement.kind != "v2_match")
      return;
    MatchLabels labels;
    for (const auto& branch : statement.cases) {
      const auto line = branch.line;
      for (const auto& range : branch.ranges)
        labels.add(range.min, range.max, std::to_string(range.min) + ".." +
                   std::to_string(range.max), line);
      for (const auto& part : branch.values) {
        const auto expression = analysis_formula(program, parse_expression(part, line),
                                                 functions);
        if (core::expression_calls_any(expression, functions))
          continue;
        if (const auto literal = core::validation_literal(expression, constants_)) {
          if (const auto number = core::numeric_value_of_expression(*literal, constants_))
            labels.add(*number, *number, part, line);
        } else if (core::is_numeric_constant(expression, constants_)) {
          // Identical constant expressions always agree, even when their
          // calculator result cannot be inferred (e.g. fractional powers).
          // Repeated dynamic labels can perform distinct calls.
          const auto* value = &expression;
          while (value->kind == "identifier" && constants_.contains(value->name))
            value = &constants_.at(value->name);
          const auto [first, fresh] = labels.unresolved.emplace(core::expression_source(*value), line);
          if (!fresh)
            MatchLabels::duplicate(part, line, first->second);
        }
      }
    }
  }

  V2MatchCase parse_match_labels(const std::string& left, int line) {
    V2MatchCase branch{.line = line};
    for (const auto& part : split_args(left, line)) {
      static const std::regex range_regex(R"(^([+-]?\w+)\s*\.\.\s*([+-]?\w+)$)");
      std::smatch match;
      if (!std::regex_match(part, match, range_regex)) {
        branch.values.push_back(part);
        continue;
      }
      const int min = integer_bound(match[1].str(), line);
      const int max = integer_bound(match[2].str(), line);
      if (min > max)
        throw ParseError("Match range '" + part + "' must be ascending", line);
      // Even a two-element range excludes fractions. On the MK-61
      // 0.99999999 - 1 rounds to zero, so plain equality isn't sufficient.
      branch.ranges.push_back({branch.values.size(), min, max});
    }
    return branch;
  }

  // At statement boundaries a field can have the spelling of a declaration
  // keyword. Use the same token boundary during binding and parsing.
  static bool field_update(const std::string& text) {
    static const std::regex update(R"(^[A-Za-z_]\w*\s*(?:\+\+|--|(?:\*\*|[+*/%^-])?=(?!=)|\[))");
    return std::regex_search(text, update);
  }

  // Bind explicit user calls before either the parser or an optimizer can
  // introduce a builtin with the same spelling. This includes forward calls.
  void bind_language_calls(const std::string& source) {
    std::map<std::string, std::string> functions;
    V2Program declarations;
    static const std::regex shadow(R"(^fn\s+([A-Za-z_]\w*)\s*\()");
    for (const auto& line : lines_) {
      if (starts_with(line.text, "fn ")) {
        std::smatch match;
        if (std::regex_search(line.text, match, shadow)) {
          const std::string name = match[1].str();
          // Check the spelling before introducing an internal name for a builtin override.
          if (kReservedRuleNames.contains(name))
            throw ParseError("Function name '" + name + "' is reserved", line.line);
          if (!builtin_name(lower_ascii_text(name)))
            continue;
          std::string internal = "__mkpro_user_" + name;
          while (source.find(internal) != std::string::npos)
            internal += "_";
          source_function_names_.emplace(internal, name);
          functions[name] = std::move(internal);
        }
      } else if (starts_with(line.text, "const ") && !field_update(line.text)) {
        declarations.consts.push_back(parse_const(line));
      }
    }
    if (!declarations.consts.empty()) {
      // The compiler reports invalid const declarations. Here only their
      // resolved values are needed for static bounds and case labels.
      std::vector<Diagnostic> errors;
      core::index_v2_constants(declarations, constants_, errors);
    }
    if (functions.empty() &&
        (declarations.consts.empty() || source.find("..") == std::string::npos))
      return;
    // Match entire strings first so quoted examples and display text are inert.
    static const std::regex calls(
        R"re("(?:\\.|[^"\\])*"|\b(random)\s*\(\s*(-?\w+)\s*\.\.\s*(-?\w+)\s*\)|\b([A-Za-z_]\w*)(?=\s*\())re",
        std::regex::icase);
    for (auto& line : lines_) {
      if (line.text.find('(') == std::string::npos)
        continue;
      std::string result;
      auto last = line.text.cbegin();
      for (std::sregex_iterator it(last, line.text.cend(), calls), end; it != end; ++it) {
        const auto& match = *it;
        std::string replacement;
        if (match[1].matched) {
          const int low = integer_bound(match[2].str(), line.line);
          const int high = integer_bound(match[3].str(), line.line);
          if (std::abs(low) > 99'999'999 || std::abs(high) > 99'999'999)
            throw ParseError("random range bounds must have at most eight digits", line.line);
          replacement = "random(" + std::to_string(low) + ".." + std::to_string(high) + ")";
        } else if (const auto fn = functions.find(match[4].str()); fn != functions.end()) {
          replacement = fn->second;
        } else {
          continue;
        }
        result.append(last, match[0].first);
        result += replacement;
        last = match[0].second;
      }
      if (last != line.text.cbegin()) {
        result.append(last, line.text.cend());
        line.text = std::move(result);
      }
    }
  }

  V2Program parse_v2_program() {
    const SourceLine header = next();
    static const std::regex program_regex(R"(^program\s+([A-Za-z_][A-Za-z0-9_]*)\s*\{$)");
    std::smatch match;
    if (!std::regex_match(header.text, match, program_regex)) {
      throw ParseError("Program must look like 'program Name {'", header.line);
    }
    V2Program program;
    program.name = match[1].str();
    program.line = header.line;
    static const std::regex precision_regex(R"(^precision\s+([0-9]+)$)");
    std::set<std::string> boards, functions;
    const auto declare = [](auto& names, const auto& declaration) {
      if (!names.insert(declaration.name).second)
        throw ParseError("Duplicate declaration '" + declaration.name + "'", declaration.line);
    };

    while (!done()) {
      const SourceLine line = peek();
      if (starts_with(line.text, "precision") &&
          std::regex_match(line.text, match, precision_regex)) {
        if (program.decimal_precision)
          throw ParseError("Duplicate precision declaration", line.line);
        if (!program.body.empty())
          throw ParseError("Declare precision before executable statements", line.line);
        const int precision = integer_bound(match[1].str(), line.line);
        if (precision <= 8)
          throw ParseError("Extended precision requires more than eight digits", line.line);
        program.decimal_precision = precision;
        ++index_;
        continue;
      }
      if (line.text == "}") {
        ++index_;
        for (const auto& board : program.boards)
          declare(boards, board);
        for (const auto& world : program.worlds)
          declare(boards, world);
        for (const auto& rule : program.rules)
          declare(functions, rule);
        // All uses, including assignment targets and type checks, must see
        // the same public formula as the code generator.
        expand_score_calls(program);
        const auto check_labels = [&](const V2Statement& s) {
          validate_match_labels(s, program, functions);
        };
        visit_statements(program.body, check_labels);
        for (const auto& rule : program.rules)
          visit_statements(rule.body, check_labels);
        ValueExpressions(program, lines_).run(constants_, source_function_names_, check_);
        append_implicit_read_state_fields(program);
        collect_inline_screens(program);
        rewrite_v2_spatial_expressions(program);
        return program;
      }
      if (field_update(line.text)) {
        append_statement(program.body);
        continue;
      }
      if (starts_with(line.text, "const ")) {
        ++index_;
        program.consts.push_back(parse_const(line));
        continue;
      }
      if (line.text == "state {") {
        ++index_;
        auto fields = parse_state_block(program);
        for (const auto& field : fields)
          declare(state_names_, field);
        program.state.insert(program.state.end(), fields.begin(), fields.end());
        continue;
      }
      if (auto board = parse_board_declaration(line); board.has_value()) {
        ++index_;
        program.boards.push_back(std::move(*board));
        continue;
      }
      if (auto world = parse_compact_board_declaration(line); world.has_value()) {
        ++index_;
        program.worlds.push_back(std::move(*world));
        continue;
      }
      if (starts_with(line.text, "board ")) {
        throw ParseError("Board must look like 'board name(0..9, 0..9)' or 'board name(encoding)'",
                         line.line);
      }
      if (starts_with(line.text, "fn ")) {
        program.rules.push_back(parse_rule(line.text));
        continue;
      }
      const bool known_statement_block =
          std::regex_search(line.text, std::regex(R"(^(match|if|unless|while|loop|for)\b)")) ||
          line.text == "raw {";
      if (starts_with(line.text, "input ") ||
          (ends_with(line.text, "{") && !known_statement_block)) {
        throw ParseError("Unexpected program line '" + line.text + "'", line.line);
      }
      append_statement(program.body);
    }

    throw ParseError("Unclosed program block", header.line);
  }

  void parse_expected_mode(const SourceLine& line, V2Program& program) {
    static const std::regex mode_regex(
        R"mkpro(^(expected_mode|expected_mode_only)\(\s*"([^"]+)"\s*\)$)mkpro");
    std::smatch match;
    std::optional<std::string> mode;
    if (std::regex_match(line.text, match, mode_regex))
      mode = normalize_expected_mode_text(match[2].str());
    if (!mode.has_value()) {
      throw ParseError(
          "State setup mode check must look like 'expected_mode(\"rad\")' or "
          "'expected_mode_only(\"rad\")' with a mode string starting with r, d, or g",
          line.line);
    }
    if (program.expected_mode.has_value()) {
      throw ParseError("State setup mode check may only be declared once", line.line);
    }
    program.expected_mode =
        V2ExpectedMode{.mode = *mode, .line = line.line, .only = match[1].str() == "expected_mode_only"};
  }

  void append_implicit_read_state_fields(V2Program& program) {
    std::set<std::string> declared;
    for (const V2StateField& field : program.state)
      declared.insert(field.name);

    std::vector<V2StateField> implicit_fields;
    auto add = [&](const std::string& name, int line) {
      if (!declared.insert(name).second)
        return;
      implicit_fields.push_back(V2StateField{
          .name = name,
          .type = "packed",
          .implicit = true,
          .line = line,
      });
    };

    const auto collect = [&](const auto& statements, const std::vector<std::string>& params) {
      visit_statements(statements, [&](const V2Statement& s) {
        if (s.kind == "v2_read" && s.target &&
            std::find(params.begin(), params.end(), *s.target) == params.end())
          add(*s.target, s.line);
      });
    };

    collect(program.body, {});
    for (const V2Rule& rule : program.rules)
      collect(rule.body, rule.params);
    program.state.insert(program.state.end(), implicit_fields.begin(), implicit_fields.end());
  }

  static std::optional<std::string> display_literal_text(const std::vector<DisplayItem>& items) {
    std::string text;
    for (const DisplayItem& item : items) {
      if (item.kind != "literal")
        return std::nullopt;
      text += item.text;
    }
    return text;
  }

  static std::string display_item_key(const std::vector<DisplayItem>& items) {
    std::ostringstream out;
    for (const DisplayItem& item : items) {
      if (item.kind == "literal") {
        out << "literal\0" << item.text << '\0';
      } else {
        out << "source\0" << item.name << '\0';
        if (item.width.has_value())
          out << *item.width;
        out << '\0';
        if (item.pad.has_value())
          out << *item.pad;
        out << '\0';
      }
    }
    return out.str();
  }

  static void assign_inline_screen_name(
      V2Statement& statement, const std::vector<DisplayItem>& items,
      std::vector<std::pair<std::string, std::string>>& screens, int& next) {
    const std::string key = display_item_key(items);
    const auto existing =
        std::find_if(screens.begin(), screens.end(),
                     [&](const auto& entry) { return entry.first == key; });
    if (existing != screens.end()) {
      statement.inline_name = existing->second;
      return;
    }
    const std::string name =
        "__inline_show_" + std::to_string(statement.line) + "_" + std::to_string(next++);
    statement.inline_name = name;
    screens.emplace_back(key, name);
  }

  static void collect_inline_screens(V2Program& program) {
    std::vector<std::pair<std::string, std::string>> screens;
    int next = 0;

    const auto visit_action = [&](V2StatementPtr& action, const auto& visit_statement) -> void {
      if (action != nullptr)
        visit_statement(*action, visit_statement);
    };
    const auto visit_statements = [&](std::vector<V2Statement>& statements,
                                      const auto& visit_statement) -> void {
      for (V2Statement& statement : statements)
        visit_statement(statement, visit_statement);
    };
    const auto visit_statement = [&](V2Statement& statement, const auto& self) -> void {
      if ((statement.kind == "v2_show" || statement.kind == "v2_preview") && statement.items) {
        assign_inline_screen_name(statement, *statement.items, screens, next);
      }
      if (statement.kind == "v2_stop" && statement.items.has_value() &&
          !display_literal_text(*statement.items).has_value()) {
        assign_inline_screen_name(statement, *statement.items, screens, next);
      }

      visit_statements(statement.body, self);
      visit_statements(statement.then_body, self);
      visit_statements(statement.else_body, self);
      for (V2MatchCase& match_case : statement.cases)
        visit_action(match_case.action, self);
      visit_action(statement.otherwise, self);
    };

    visit_statements(program.body, visit_statement);
    for (V2Rule& rule : program.rules)
      visit_statements(rule.body, visit_statement);
  }

  V2Const parse_const(const SourceLine& line) {
    static const std::regex const_regex(R"(^const\s+([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(.+)$)");
    std::smatch match;
    if (!std::regex_match(line.text, match, const_regex)) {
      throw ParseError("Const must look like 'const NAME = expr'", line.line);
    }
    return V2Const{.name = match[1].str(), .expr = trim(match[2].str()), .line = line.line};
  }

  void add_setup_input_domain(V2Program& program, const std::string& stack,
                              const std::string& list, int line) {
    std::set<int> values;
    std::size_t start = 0;
    while (true) {
      const std::size_t comma = list.find(',', start);
      const std::string token = trim(list.substr(start, comma - start));
      int value = 0;
      const char* const end = token.data() + token.size();
      const auto parsed = std::from_chars(token.data(), end, value);
      if (parsed.ec != std::errc{} || parsed.ptr != end || value < -99999999 ||
          value > 99999999) {
        throw ParseError("Setup input needs a nonempty set of integer literals from "
                         "-99999999 to 99999999", line);
      }
      if (!values.insert(value).second)
        throw ParseError("Duplicate value in setup input domain for stack." + stack, line);
      if (comma == std::string::npos)
        break;
      start = comma + 1U;
    }
    std::vector<int> sorted(values.begin(), values.end());
    const auto existing = std::find_if(
        program.setup_input_domains.begin(), program.setup_input_domains.end(),
        [&](const V2SetupInputDomain& domain) { return domain.stack == stack; });
    if (existing == program.setup_input_domains.end()) {
      program.setup_input_domains.push_back(V2SetupInputDomain{
          .stack = stack, .values = std::move(sorted), .line = line,
      });
    } else if (existing->values != sorted) {
      throw ParseError("Conflicting setup input domains for stack." + stack, line);
    }
  }

  std::vector<V2StateField> parse_state_block(V2Program& program) {
    std::vector<V2StateField> fields;
    while (!done()) {
      const SourceLine line = peek();
      if (line.text == "}") {
        ++index_;
        return fields;
      }
      if (starts_with(line.text, "expected_mode")) {
        ++index_;
        parse_expected_mode(line, program);
        continue;
      }
      if (ends_with(line.text, "{")) {
        auto group_fields = parse_state_group(program);
        fields.insert(fields.end(), group_fields.begin(), group_fields.end());
        continue;
      }
      ++index_;
      fields.push_back(parse_state_field(line, program));
    }
    throw ParseError("Unclosed state block", lines_.empty() ? 1 : lines_.back().line);
  }

  std::vector<V2StateField> parse_state_group(V2Program& program) {
    const SourceLine header = next();
    static const std::regex group_regex(
        R"(^([A-Za-z_][A-Za-z0-9_]*)\s*:\s*group\s*\(\s*([+-]?\w+)\s*\.\.\s*([+-]?\w+)\s*\)\s*\{$)");
    std::smatch match;
    if (!std::regex_match(header.text, match, group_regex)) {
      throw ParseError("State group must look like 'name: group(1..3) {'", header.line);
    }
    const std::string name = match[1].str();
    if (!state_names_.insert(name).second)
      throw ParseError("Duplicate state group '" + name + "'", header.line);
    const int min = integer_bound(match[2].str(), header.line);
    const int max = integer_bound(match[3].str(), header.line);
    if (max < min)
      throw ParseError("Invalid state group range '" + match[2].str() + ".." + match[3].str() + "'",
                       header.line);

    std::vector<V2StateField> fields;
    while (!done()) {
      const SourceLine line = peek();
      if (line.text == "}") {
        ++index_;
        return fields;
      }
      if (line.text.find("group") != std::string::npos) {
        throw ParseError("Nested state groups are not supported", line.line);
      }
      ++index_;
      V2StateField field = parse_state_field(line, program);
      if (field.bank.has_value()) {
        throw ParseError("State group members cannot also be indexed arrays", line.line);
      }
      const std::string member = field.name;
      field.name = name + "_" + member;
      field.bank = V2StateBankField{.name = name, .member = member, .min = min, .max = max};
      fields.push_back(std::move(field));
    }
    throw ParseError("Unclosed state group", header.line);
  }

  V2StateField parse_state_field(const SourceLine& line, V2Program& program) {
    static const std::regex field_regex(
        R"(^([A-Za-z_][A-Za-z0-9_]*)\s*:\s*([A-Za-z_][A-Za-z0-9_]*)(?:\[\s*([+-]?\w+)\s*\.\.\s*([+-]?\w+)\s*\])?(?:\(([^)]*)\))?(.*)$)");
    std::smatch match;
    if (!std::regex_match(line.text, match, field_regex)) {
      throw ParseError("State field must look like 'name: counter 0..9 = 0', 'name: packed[1..3] = "
                       "0', or 'name: cells(domain) = random()'",
                       line.line);
    }
    const std::string type = match[2].str();
    const std::unordered_set<std::string> allowed = {"flag",  "counter",    "coord",
                                                     "cells", "coord_list", "packed"};
    if (!allowed.contains(type))
      throw ParseError("Unknown state type '" + type + "'", line.line);

    V2StateField field{.name = match[1].str(), .type = type, .line = line.line};
    if (match[3].matched || match[4].matched) {
      const int bank_min = integer_bound(match[3].str(), line.line);
      const int bank_max = integer_bound(match[4].str(), line.line);
      if (bank_max < bank_min) {
        throw ParseError("Invalid indexed state range '" + match[3].str() + ".." + match[4].str() +
                             "'",
                         line.line);
      }
      if (type == "coord_list")
        throw ParseError("coord_list cannot be declared as an indexed state bank", line.line);
      field.bank = V2StateBankField{.name = field.name, .min = bank_min, .max = bank_max};
    }

    const std::string args = match[5].matched ? trim(match[5].str()) : "";
    const auto arg_list = split_args(args, line.line);
    if (type == "cells" && arg_list.size() != 1) {
      throw ParseError("cells state must look like 'name: cells(domain) = random()'", line.line);
    }
    if (type == "coord" && arg_list.size() != 1) {
      throw ParseError("coord state must look like 'name: coord(domain)'", line.line);
    }
    if (type == "coord_list" && arg_list.size() != 2) {
      throw ParseError("coord_list state must look like 'name: coord_list(domain, count)'",
                       line.line);
    }
    if (type != "cells" && type != "coord" && type != "coord_list" && !args.empty()) {
      throw ParseError("State type '" + type + "' does not take parameters", line.line);
    }
    if (type == "cells" || type == "coord")
      field.domain = arg_list.at(0);
    if (type == "coord_list") {
      field.domain = arg_list.at(0);
      const int count = integer_bound(arg_list.at(1), line.line);
      if (count < 1)
        throw ParseError(
            "coord_list count must be a positive integer, got '" + arg_list.at(1) + "'", line.line);
      field.count = count;
    }

    const std::string tail = trim(match[6].str());
    static const std::regex tail_regex(R"(^(?:([+-]?\w+)\s*\.\.\s*([+-]?\w+))?(?:\s*=\s*(.+))?$)");
    std::smatch tail_match;
    if (!std::regex_match(tail, tail_match, tail_regex)) {
      throw ParseError(
          "State field must look like 'name: counter 0..9 = 0' or 'name: cells(domain) = random()'",
          line.line);
    }
    if (type == "counter" && !tail_match[1].matched) {
      throw ParseError("counter state must look like 'name: counter 0..9 = 0'", line.line);
    }
    if (type != "counter" && tail_match[1].matched) {
      throw ParseError("State type '" + type + "' does not take a numeric range", line.line);
    }
    if (tail_match[1].matched) {
      field.min = integer_bound(tail_match[1].str(), line.line);
      field.max = integer_bound(tail_match[2].str(), line.line);
      if (field.min > field.max)
        throw ParseError("Counter range must be ascending", line.line);
    }
    if (tail_match[3].matched) {
      const std::string initial = trim(tail_match[3].str());
      if (starts_with(initial, "stack.")) {
        static const std::regex stack_initializer(
            R"(^stack\.(X2|[XYZT])(?:\s+in\s*\{([^{}]*)\})?$)");
        std::smatch stack_match;
        if (!std::regex_match(initial, stack_match, stack_initializer)) {
          throw ParseError("Use 'stack.X', 'stack.Y', 'stack.Z', 'stack.T', or 'stack.X2' "
                           "for startup stack values, optionally followed by 'in {...}'",
                           line.line);
        }
        const std::string stack = stack_match[1].str();
        field.initial_stack = stack;
        if (stack_match[2].matched)
          add_setup_input_domain(program, stack, stack_match[2].str(), line.line);
      } else {
        field.initial = initial;
      }
    }
    return field;
  }

  std::optional<V2Board> parse_board_declaration(const SourceLine& line) {
    static const std::regex board_regex(
        R"(^board\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(\s*([+-]?\w+)\s*\.\.\s*([+-]?\w+)\s*,\s*([+-]?\w+)\s*\.\.\s*([+-]?\w+)\s*\)$)");
    std::smatch match;
    if (!std::regex_match(line.text, match, board_regex))
      return std::nullopt;
    const int x_min = integer_bound(match[2].str(), line.line);
    const int x_max = integer_bound(match[3].str(), line.line);
    const int y_min = integer_bound(match[4].str(), line.line);
    const int y_max = integer_bound(match[5].str(), line.line);
    if (x_min > x_max || y_min > y_max)
      throw ParseError("Board ranges must be ascending", line.line);
    if (static_cast<long long>(x_max) - x_min >= std::numeric_limits<int>::max() ||
        static_cast<long long>(y_max) - y_min >= std::numeric_limits<int>::max())
      throw ParseError("Board range is too large", line.line);
    return V2Board{
        .name = match[1].str(),
        .x_min = x_min,
        .x_max = x_max,
        .y_min = y_min,
        .y_max = y_max,
        .width = x_max - x_min + 1,
        .height = y_max - y_min + 1,
        .line = line.line,
    };
  }

  std::optional<V2World> parse_compact_board_declaration(const SourceLine& line) {
    static const std::regex world_regex(
        R"(^board\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)\s*\)$)");
    std::smatch match;
    if (!std::regex_match(line.text, match, world_regex))
      return std::nullopt;
    static const std::unordered_set<std::string> known = {
        "corridor_plan",           "decimal_player", "floor_plan",
        "packed_decimal_zero_run", "pier_to_ship",   "row_scan",
    };
    const std::string encoding = match[2].str();
    if (!known.contains(encoding))
      throw ParseError("Unknown board encoding '" + encoding + "'.", line.line);
    const std::string name = match[1].str();
    return V2World{
        .name = name,
        .position = V2WorldPosition{.name = name, .encoding = encoding, .line = line.line},
        .line = line.line,
    };
  }

  V2Rule parse_rule(const std::string& text) {
    const SourceLine header = next();
    static const std::regex rule_regex(R"(^fn\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(([^)]*)\)\s*\{$)");
    std::smatch match;
    if (!std::regex_match(text, match, rule_regex)) {
      throw ParseError("Function must look like 'fn name(arg, ...) {'", header.line);
    }
    const std::string name = match[1].str();
    if (kReservedRuleNames.contains(name)) {
      throw ParseError("Function name '" + name + "' is reserved", header.line);
    }
    auto params = parse_comma_identifier_list(match[2].str(), header.line);
    std::set<std::string> seen;
    for (const auto& param : params) {
      if (!is_identifier_text(param))
        throw ParseError("Invalid function parameter '" + param + "'", header.line);
      if (!seen.insert(param).second)
        throw ParseError("Duplicate function parameter '" + param + "'", header.line);
    }
    return V2Rule{.name = name,
                  .params = std::move(params),
                  .body = parse_statement_block(),
                  .line = header.line};
  }

  std::vector<V2Statement> parse_statement_block() {
    std::vector<V2Statement> statements;
    while (!done()) {
      const SourceLine line = peek();
      if (line.text == "}") {
        ++index_;
        return statements;
      }
      append_statement(statements);
    }
    throw ParseError("Unclosed statement block", lines_.empty() ? 1 : lines_.back().line);
  }

  // Use the ordinary counted-while representation whenever possible, so a
  // range loop has the same optimization opportunities as its expanded form.
  void append_statement(std::vector<V2Statement>& statements) {
    if (!ends_with(peek().text, "{") ||
        (!starts_with(peek().text, "for ") && !starts_with(peek().text, "for\t"))) {
      statements.push_back(parse_statement());
      return;
    }
    const SourceLine header = next();
    static const std::regex range(
        R"(^for\s+([A-Za-z_][A-Za-z0-9_]*)\s+in\s+(.+?)(?:\s+step\s+([+-]?\w+))?\s*\{$)");
    std::smatch match;
    if (!std::regex_match(header.text, match, range))
      throw ParseError("Expected 'for name in first..last [step integer] {'", header.line);
    const std::string name = match[1].str();
    const auto bounds = split_top_level(match[2].str(), "..");
    if (bounds.size() != 2 || bounds.front().empty() || bounds.back().empty())
      throw ParseError("Expected 'for name in first..last [step integer] {'", header.line);
    const auto& first = bounds.front();
    const auto& last = bounds.back();
    const auto initial = parse_expression(first, header.line);
    const auto bound = parse_expression(last, header.line);
    const int step = match[3].matched ? integer_bound(match[3].str(), header.line) : 1;
    const bool descending = step < 0;
    if (step == 0)
      throw ParseError("The step of a for loop cannot be zero", header.line);
    // A read in the initializer uses the same keyboard protocol as a
    // standalone assignment, including after a branch ending in pause.
    statements.push_back(parse_inline_statement(name + " = " + first, header.line));
    V2Statement loop{
        .kind = "v2_while",
        .predicate =
            V2Predicate{
                .kind = "v2_compare", .left = name, .op = descending ? ">=" : "<=", .right = last},
        .line = header.line};
    V2Statement update{.kind = "v2_update",
                       .target = name,
                       .expr = std::to_string(std::abs(step)),
                       .op = descending ? "-=" : "+=",
                       .line = header.line};
    // Keep a call in the test itself. It must run once on entry and once
    // after each step, and its effects must be visible to the call graph.
    if (!core::expression_is_call_free(bound))
      move_loop_predicate_to_condition(loop);
    auto parsed = parse_loop_body(std::move(loop), std::move(update));
    if (parsed.kind == "v2_while")
      check_for_progress(initial, bound, step, parsed, name, header.line);
    statements.push_back(std::move(parsed));
  }

  void check_for_progress(const Expression& first, const Expression& last, int step,
                          const V2Statement& loop, const std::string& name, int line) const {
    if (!core::expression_is_call_free(first) ||
        !core::constant_range_stalls(first, last, step, constants_))
      return;
    // Do not reject an intentional early exit or a loop that updates
    // its own index. The final statement is our generated increment.
    for (std::size_t i = 0; i + 1 < loop.body.size(); ++i) {
      const auto& s = loop.body[i];
      if ((s.target && *s.target == name) ||
          (s.kind != "v2_show" && s.kind != "v2_preview" && s.kind != "v2_assign" &&
           s.kind != "v2_update" && s.kind != "v2_read"))
        return;
      bool calls = false;
      core::visit_statement_expressions(s, [&](const std::string& text, int) {
        if (text.find('(') != std::string::npos)
          calls |= !core::expression_is_call_free(parse_expression(text, s.line));
      });
      if (calls)
        return;
    }
    throw ParseError("The for step cannot advance '" + name +
                         "' at MK-61 precision. Use a larger step or a smaller range",
                     line);
  }

  static void move_loop_predicate_to_condition(V2Statement& loop) {
    loop.kind = "v2_logical_while";
    loop.body.push_back(V2Statement{
        .kind = "v2_condition", .predicate = std::move(loop.predicate), .line = loop.line});
    loop.predicate.reset();
  }

  V2Statement parse_loop_body(V2Statement loop, std::optional<V2Statement> step = std::nullopt) {
    loop_transfers_.push_back(false);
    auto actions = parse_statement_block();
    const bool transfers = loop_transfers_.back();
    loop_transfers_.pop_back();
    if (!transfers) {
      if (step)
        actions.push_back(std::move(*step));
      (loop.has_logical_condition() ? loop.then_body : loop.body) = std::move(actions);
      return loop;
    }

    // Keep the iteration step separate. A continue jumps to it and a break
    // bypasses it. A plain loop has no condition and can exit via break.
    if (loop.predicate)
      move_loop_predicate_to_condition(loop);
    loop.kind = "v2_control_loop";
    loop.then_body = std::move(actions);
    if (step)
      loop.else_body.push_back(std::move(*step));
    return loop;
  }

  V2Statement parse_statement() {
    const SourceLine line = peek();
    if (starts_with(line.text, "match ") && ends_with(line.text, "{")) {
      ++index_;
      return parse_match(line.text, line.line);
    }
    if (starts_with(line.text, "unless ") && ends_with(line.text, "{")) {
      ++index_;
      SourceLine rewritten{.text = "if " + line.text.substr(std::string("unless ").size()),
                           .line = line.line};
      return parse_if(rewritten, true);
    }
    if (starts_with(line.text, "if ") && ends_with(line.text, "{")) {
      ++index_;
      return parse_if(line);
    }
    if (line.text == "else {" || starts_with(line.text, "else if ")) {
      throw ParseError("'else' without matching 'if'", line.line);
    }
    if (starts_with(line.text, "while ") && ends_with(line.text, "{")) {
      ++index_;
      constexpr auto prefix_size = std::string_view("while ").size();
      const auto test = trim(line.text.substr(prefix_size, line.text.size() - prefix_size - 1));
      auto statement = conditional_statement(parse_condition(test, line.line).value(), true, false);
      return parse_loop_body(std::move(statement));
    }
    if (line.text == "loop {") {
      ++index_;
      return parse_loop_body(V2Statement{.kind = "v2_loop", .line = line.line});
    }
    if (line.text == "raw {") {
      ++index_;
      return parse_raw(line.line);
    }
    ++index_;
    return parse_inline_statement(line.text, line.line);
  }

  V2Statement parse_raw(int line) {
    V2Statement statement;
    statement.kind = "v2_raw";
    statement.line = line;
    bool saw_code = false;
    bool saw_clobbers = false;
    while (!done()) {
      const SourceLine body_line = peek();
      if (body_line.text == "}") {
        ++index_;
        if (!saw_code)
          throw ParseError("Raw block must contain code { ... }", line);
        if (!saw_clobbers)
          throw ParseError("Raw block must declare clobbers", line);
        if (statement.preserves.empty())
          statement.preserves.push_back("state");
        if (std::ranges::find(statement.clobbers, "state") != statement.clobbers.end()) {
          throw ParseError(
              "Raw block cannot clobber high-level state; return values through returns X -> name",
              line);
        }
        validate_raw_inputs(statement.inputs, line);
        return statement;
      }
      if (starts_with(body_line.text, "takes ")) {
        ++index_;
        for (auto input : parse_raw_inputs(body_line.text.substr(std::string("takes ").size()),
                                           body_line.line)) {
          if (std::ranges::any_of(statement.inputs, [&input](const auto& existing) {
                return existing.slot == input.slot;
              })) {
            throw ParseError("Raw input for " + input.slot + " is declared more than once",
                             input.line);
          }
          statement.inputs.push_back(std::move(input));
        }
        continue;
      }
      if (starts_with(body_line.text, "returns ")) {
        ++index_;
        if (!statement.outputs.empty()) {
          throw ParseError("Raw block currently supports one return value", body_line.line);
        }
        statement.outputs.push_back(parse_raw_output(
            body_line.text.substr(std::string("returns ").size()), body_line.line));
        continue;
      }
      if (starts_with(body_line.text, "clobbers ")) {
        ++index_;
        if (saw_clobbers)
          throw ParseError("Raw block must declare clobbers only once", body_line.line);
        saw_clobbers = true;
        statement.clobbers = parse_raw_contract_list(
            body_line.text.substr(std::string("clobbers ").size()), body_line.line);
        continue;
      }
      if (starts_with(body_line.text, "preserves ")) {
        ++index_;
        if (!statement.preserves.empty())
          throw ParseError("Raw block must declare preserves only once", body_line.line);
        statement.preserves = parse_raw_contract_list(
            body_line.text.substr(std::string("preserves ").size()), body_line.line);
        if (std::ranges::find(statement.preserves, "state") == statement.preserves.end())
          throw ParseError("Raw preserves list must include state", body_line.line);
        continue;
      }
      if (body_line.text == "code {") {
        ++index_;
        if (saw_code)
          throw ParseError("Raw block must contain only one code block", body_line.line);
        saw_code = true;
        statement.lines = parse_raw_code_block(body_line.line);
        continue;
      }
      throw ParseError("Unexpected raw line '" + body_line.text + "'", body_line.line);
    }
    throw ParseError("Unclosed raw block", line);
  }

  std::vector<RawBlockLine> parse_raw_code_block(int line) {
    std::vector<RawBlockLine> lines;
    while (!done()) {
      const SourceLine raw_line = next();
      if (raw_line.text == "}")
        return lines;
      lines.push_back(RawBlockLine{.text = raw_line.text, .line = raw_line.line});
    }
    throw ParseError("Unclosed raw code block", line);
  }

  V2Statement parse_if(const SourceLine& line, bool negated = false) {
    static const std::regex if_regex(R"(^if\s+(.+)\s*\{$)");
    std::smatch match;
    if (!std::regex_match(line.text, match, if_regex)) {
      throw ParseError("If must look like 'if predicate {'", line.line);
    }
    auto statement = conditional_statement(parse_condition(trim(match[1].str()), line.line).value(),
                                           false, negated);
    statement.then_body = parse_statement_block();
    auto else_body = parse_else_body();
    if (else_body.has_value()) {
      statement.has_else_body = true;
      statement.else_body = std::move(*else_body);
    }
    return statement;
  }

  std::optional<std::vector<V2Statement>> parse_else_body() {
    if (done())
      return std::nullopt;
    const SourceLine line = peek();
    if (line.text == "else {") {
      ++index_;
      return parse_statement_block();
    }
    if (starts_with(line.text, "else if ") && ends_with(line.text, "{")) {
      ++index_;
      std::vector<V2Statement> result;
      result.push_back(parse_if(
          SourceLine{.text = line.text.substr(std::string("else ").size()), .line = line.line}));
      return result;
    }
    return std::nullopt;
  }

  V2Statement parse_match(const std::string& text, int line) {
    static const std::regex match_regex(R"(^match\s+(.+?)\s*\{$)");
    std::smatch match;
    if (!std::regex_match(text, match, match_regex)) {
      throw ParseError("Match must look like 'match expr {'", line);
    }
    V2Statement statement;
    statement.kind = "v2_match";
    statement.expr = trim(match[1].str());
    statement.line = line;
    while (!done()) {
      const SourceLine body_line = next();
      if (body_line.text == "}")
        return statement;
      static const std::regex arrow_regex(R"(^(.+?)\s*=>\s*(.+)$)");
      std::smatch arrow;
      if (!std::regex_match(body_line.text, arrow, arrow_regex)) {
        throw ParseError("Match cases must look like 'value => action' or 'value => {'",
                         body_line.line);
      }
      const std::string left = trim(arrow[1].str());
      const std::string right = trim(arrow[2].str());
      V2Statement action = right == "{" ? V2Statement{.kind = "v2_block",
                                                      .body = parse_statement_block(),
                                                      .line = body_line.line}
                                        : parse_inline_statement(right, body_line.line);
      if (left == "otherwise") {
        if (statement.otherwise)
          throw ParseError("Duplicate 'otherwise' in match", body_line.line);
        statement.otherwise = std::make_shared<V2Statement>(std::move(action));
      } else {
        auto branch = parse_match_labels(left, body_line.line);
        branch.action = std::make_shared<V2Statement>(std::move(action));
        statement.cases.push_back(std::move(branch));
      }
    }
    throw ParseError("Unclosed match block", line);
  }

  V2Statement parse_inline_statement(const std::string& text, int line) {
    if (text == "break" || text == "continue") {
      if (loop_transfers_.empty())
        throw ParseError("'" + text + "' is only allowed inside a loop", line);
      loop_transfers_.back() = true;
      return V2Statement{.kind = "v2_" + text, .line = line};
    }
    if (auto pause = parse_named_call(text, "pause"); pause.has_value())
      return parse_pause(pause->second, line);
    if (auto preview = parse_named_call(text, "preview"); preview.has_value()) {
      const std::string expr = trim(preview->second);
      if (expr.empty())
        throw ParseError("Preview must look like 'preview(expr)'", line);
      if (starts_with(expr, "\"") || expr.find(':') != std::string::npos ||
          split_top_level(expr, ",").size() > 1) {
        V2Statement statement{.kind = "v2_preview", .line = line};
        statement.items = parse_display_item_list(expr, line);
        return statement;
      }
      return V2Statement{.kind = "v2_preview", .expr = expr, .line = line};
    }
    if (auto halt = parse_named_call(text, "halt"); halt.has_value())
      return parse_halt(halt->second, line);

    static const std::regex read_assignment(R"(^([A-Za-z_][A-Za-z0-9_]*)\s*=\s*read\s*\(\s*\)$)",
                                            std::regex::icase);
    std::smatch read_match;
    if (std::regex_match(text, read_match, read_assignment)) {
      return V2Statement{.kind = "v2_read", .target = read_match[1].str(), .line = line};
    }
    if (ends_with(text, "++") || ends_with(text, "--")) {
      const auto target = trim(text.substr(0, text.size() - 2));
      validate_assignment_target(target, line);
      return V2Statement{
          .kind = "v2_update",
          .target = target,
          .expr = "1",
          .op = text.back() == '+' ? "+=" : "-=",
          .line = line,
      };
    }
    if (auto equal = find_assignment_equal(text); equal.has_value()) {
      auto start = *equal;
      if (start > 0 && std::string_view("+-*/%^").find(text[start - 1]) != std::string_view::npos) {
        --start;
        if (start > 0 && text[start] == '*' && text[start - 1] == '*')
          --start;
      }
      const std::string target = trim(text.substr(0, start));
      validate_assignment_target(target, line);
      const std::string rhs = trim(text.substr(*equal + 1));
      if (rhs.empty())
        throw ParseError("Expected a value after assignment", line);
      if (start != *equal)
        return V2Statement{.kind = "v2_update",
                           .target = target,
                           .expr = rhs,
                           .op = text.substr(start, *equal + 1 - start),
                           .line = line};
      return V2Statement{
          .kind = "v2_assign",
          .target = target,
          .expr = rhs,
          .line = line,
      };
    }
    if (starts_with(text, "pause "))
      throw ParseError("Pause must look like 'pause(...)'", line);
    if (starts_with(text, "preview "))
      throw ParseError("Preview must look like 'preview(expr)'", line);
    if (std::regex_match(text, std::regex(R"(^read\s+[A-Za-z_][A-Za-z0-9_]*$)"))) {
      throw ParseError("Read input with 'name = read()'", line);
    }
    if (starts_with(text, "read "))
      throw ParseError("Read input with 'name = read()'", line);
    if (text == "return" || starts_with(text, "return ")) {
      const std::string expr = trim(text.substr(std::string("return").size()));
      if (expr.empty())
        throw ParseError("'return' must return a value, e.g. 'return x + 1'", line);
      return V2Statement{.kind = "v2_return", .expr = expr, .line = line};
    }
    if (auto call = parse_call(text); call.has_value()) {
      if (call->first == "break" || call->first == "continue")
        throw ParseError("Write '" + call->first + "' without parentheses", line);
      return V2Statement{
          .kind = "v2_invoke",
          .name = call->first,
          .args = split_args(call->second, line),
          .line = line,
      };
    }
    if (std::regex_match(text, std::regex(R"(^[A-Za-z_][A-Za-z0-9_]*(?:\s+.+)?$)"))) {
      throw ParseError("Function calls must look like 'name(...)'", line);
    }
    throw ParseError("Unexpected statement '" + text + "'", line);
  }

  V2Statement parse_pause(const std::string& args_text, int line) {
    V2Statement statement;
    statement.kind = "v2_show";
    apply_display_call(statement, args_text, line, false);
    statement.line = line;
    return statement;
  }

  V2Statement parse_halt(const std::string& args_text, int line) {
    const std::string trimmed = trim(args_text);
    V2Statement statement;
    statement.kind = "v2_stop";
    statement.line = line;
    // The full diagnostic screen has three punctuation marks. It is
    // terminal, not a decimal literal or a resumable display fragment.
    if (trimmed.size() == 17U && trimmed.front() == '"' && trimmed.back() == '"') {
      const auto text = trimmed.substr(1, trimmed.size() - 2U);
      if (core::passes::terminal_word_integer(text)) {
        statement.items = std::vector<DisplayItem>{
            DisplayItem{.kind = "literal", .text = text, .line = line}};
        return statement;
      }
    }
    if (trimmed.empty()) {
      statement.target = "0";
      return statement;
    }
    if (trimmed.find(':') == std::string::npos && split_top_level(trimmed, ",").size() == 1 &&
        !starts_with(trimmed, "\"")) {
      statement.target = trimmed;
      return statement;
    }
    apply_display_call(statement, args_text, line, true);
    return statement;
  }

  void apply_display_call(V2Statement& statement, const std::string& args_text, int line,
                          bool halt) {
    const std::string trimmed = trim(args_text);
    if (trimmed.empty()) {
      statement.items = std::vector<DisplayItem>{};
      return;
    }
    if (!halt && is_numeric_literal_text(trimmed)) {
      statement.target = trimmed;
      return;
    }
    statement.items = parse_display_item_list(trimmed, line);
  }

  void validate_assignment_target(const std::string& target, int line) {
    if (is_identifier_text(target))
      return;
    Expression expr = parse_expression(normalize_v2_expression_text(target), line);
    if (expr.kind == "indexed")
      return;
    throw ParseError("Invalid assignment target '" + target + "'", line);
  }

  std::vector<V2RawInput> parse_raw_inputs(const std::string& text, int line) {
    std::vector<V2RawInput> inputs;
    static const std::regex input_regex(R"(^\s*(X|Y|Z|T)\s*=\s*(.+)$)", std::regex::icase);
    for (const auto& part : split_args(text, line)) {
      std::smatch match;
      if (!std::regex_match(part, match, input_regex)) {
        throw ParseError("Raw input must look like 'takes X = expr'", line);
      }
      std::string slot = match[1].str();
      std::ranges::transform(slot, slot.begin(),
                             [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
      inputs.push_back(V2RawInput{.slot = slot, .expr = trim(match[2].str()), .line = line});
    }
    return inputs;
  }

  V2RawOutput parse_raw_output(const std::string& text, int line) {
    const std::string trimmed = trim(text);
    static const std::regex explicit_regex(R"(^X\s*->\s*([A-Za-z_][A-Za-z0-9_]*)$)",
                                           std::regex::icase);
    static const std::regex shorthand_regex(R"(^([A-Za-z_][A-Za-z0-9_]*)$)");
    std::smatch match;
    if (std::regex_match(trimmed, match, explicit_regex) ||
        std::regex_match(trimmed, match, shorthand_regex)) {
      return V2RawOutput{.target = match[1].str(), .line = line};
    }
    throw ParseError("Raw output must look like 'returns X -> name'", line);
  }

  std::vector<std::string> parse_raw_contract_list(const std::string& text, int line) {
    std::vector<std::string> values;
    for (const auto& item : split_args(text, line))
      values.push_back(normalize_raw_contract_item(item, line));
    if (values.empty())
      throw ParseError("Raw contract list must not be empty", line);
    if (std::ranges::find(values, "none") != values.end() && values.size() > 1) {
      throw ParseError("Raw contract item 'none' cannot be combined with other items", line);
    }
    std::vector<std::string> unique;
    for (const auto& value : values) {
      if (std::ranges::find(unique, value) == unique.end())
        unique.push_back(value);
    }
    return unique;
  }

  std::string normalize_raw_contract_item(const std::string& text, int line) {
    std::string value = trim(text);
    std::string lower = value;
    std::ranges::transform(lower, lower.begin(),
                           [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (lower == "none" || lower == "state" || lower == "stack" || lower == "display" ||
        lower == "flags" || lower == "memory") {
      return lower;
    }
    std::string upper = value;
    std::ranges::transform(upper, upper.begin(),
                           [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    if (upper == "X" || upper == "Y" || upper == "Z" || upper == "T" || upper == "X1") {
      return upper;
    }
    static const std::regex register_regex(R"(^R?([0-9a-e])$)", std::regex::icase);
    std::smatch match;
    if (std::regex_match(value, match, register_regex)) {
      std::string reg = match[1].str();
      std::ranges::transform(reg, reg.begin(),
                             [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
      return "R" + reg;
    }
    throw ParseError("Unknown raw contract item '" + text + "'", line);
  }

  void validate_raw_inputs(const std::vector<V2RawInput>& inputs, int line) {
    auto has = [&inputs](std::string_view slot) {
      return std::ranges::any_of(inputs, [slot](const auto& input) { return input.slot == slot; });
    };
    if (has("T") && (!has("Z") || !has("Y") || !has("X"))) {
      throw ParseError("Raw input T requires Z, Y, and X inputs", line);
    }
    if (has("Z") && (!has("Y") || !has("X"))) {
      throw ParseError("Raw input Z requires Y and X inputs", line);
    }
    if (has("Y") && !has("X"))
      throw ParseError("Raw input Y requires an X input", line);
  }

  [[nodiscard]] bool done() const {
    return index_ >= lines_.size();
  }

  SourceLine peek() const {
    if (done()) {
      throw ParseError("Unexpected end of file", lines_.empty() ? 1 : lines_.back().line);
    }
    return lines_.at(index_);
  }

  SourceLine next() {
    const SourceLine line = peek();
    ++index_;
    return line;
  }

  std::vector<SourceLine> lines_;
  std::set<std::string> state_names_;
  std::map<std::string, std::string> source_function_names_;
  std::map<std::string, Expression> constants_;
  std::vector<bool> loop_transfers_;
  ParseOptions options_;
  const SourceCheck& check_;
  std::size_t index_ = 0;
};

} // namespace

ParseError::ParseError(const std::string& message, int line)
    : std::runtime_error(message + " at line " + std::to_string(line)), line_(line) {}

int ParseError::line() const noexcept {
  return line_;
}

namespace {

// Expand the public three-argument operation at the source boundary. Only
// the constant folder can introduce a two-operand, center-bound helper.
// Walk parsed expression slots, never strings, comments or raw code.
void expand_score_calls(V2Program& program) {
  for (const auto& rule : program.rules)
    if (rule.name == "packed_score")
      return;
  const auto identifier = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
  };
  const auto expand = [&](std::string& text, int line) {
    // Innermost calls first. Use the same argument grammar as procedure calls.
    for (auto pos = text.size(); pos > 0;) {
      const auto end = pos;
      if (!identifier(text[--pos]))
        continue;
      while (pos && identifier(text[pos - 1]))
        --pos;
      if (end - pos != sizeof("packed_score") - 1)
        continue;
      auto name = text.substr(pos, end - pos);
      for (auto& ch : name)
        if (ch >= 'A' && ch <= 'Z')
          ch = static_cast<char>(ch - 'A' + 'a');
      if (name != "packed_score")
        continue;
      const auto open = text.find_first_not_of(" \t\r\n", end);
      if (open == std::string::npos || text[open] != '(')
        continue;
      std::size_t close = open + 1;
      int depth = 1;
      for (; close < text.size() && depth; ++close) {
        if (text[close] == '(') ++depth;
        if (text[close] == ')') --depth;
      }
      if (depth)
        throw ParseError("Unclosed packed_score call", line);
      const auto args = split_args(text.substr(open + 1, close - open - 2), line);
      if (args.size() != 3 || args[2].empty())
        throw ParseError("packed_score(value, index, center) requires an explicit center", line);
      for (const auto& rule : program.rules)
        if (rule.name == "sqr" || rule.name == "packed_digit")
          throw ParseError("packed_score requires unshadowed sqr and packed_digit builtins", line);
      text.replace(pos, close - pos, "sqr(packed_digit(" + args[0] + ", " + args[1] +
                   ") - (" + args[2] + "))");
    }
  };
  const auto visit = [&](auto& self, V2Statement& s) -> void {
    if (s.expr) expand(*s.expr, s.line);
    if (s.target && !s.items) expand(*s.target, s.line);
    if (s.predicate) {
      expand(s.predicate->left, s.line);
      expand(s.predicate->right, s.line);
      expand(s.predicate->item, s.line);
    }
    for (auto& arg : s.args) expand(arg, s.line);
    for (auto& input : s.inputs) expand(input.expr, s.line);
    if (s.items)
      for (auto& item : *s.items)
        if (item.expr) {
          const auto old = item.name;
          expand(item.name, item.line);
          if (item.name != old)
            item.expr = parse_expression(item.name, item.line);
        }
    for (auto* children : {&s.body, &s.then_body, &s.else_body})
      for (auto& child : *children) self(self, child);
    for (auto& branch : s.cases) {
      for (auto& label : branch.values)
        expand(label, branch.line);
      if (branch.action)
        self(self, *branch.action);
    }
    if (s.otherwise) self(self, *s.otherwise);
  };
  for (auto& constant : program.consts) expand(constant.expr, constant.line);
  for (auto& field : program.state)
    if (field.initial) expand(*field.initial, field.line);
  for (auto& statement : program.body) visit(visit, statement);
  for (auto& rule : program.rules)
    for (auto& statement : rule.body) visit(visit, statement);
}

} // namespace

ProgramAst parse_program(const std::string& source, ParseOptions options) {
  return parse_program(source, options, {});
}

ProgramAst parse_program(const std::string& source, ParseOptions options, const SourceCheck& check) {
  return Parser(source, options, check).parse_program();
}

std::string normalize_v2_expression_text(const std::string& text) {
  if (text.find(".floor") == std::string::npos)
    return trim(text);
  static const std::regex floor_regex(R"(\b([A-Za-z_][A-Za-z0-9_]*)\.floor\b)");
  return trim(std::regex_replace(text, floor_regex, "int($1 / 100)"));
}

namespace {

Expression parse_uncached_expression(const std::string& text, int line) {
  return ExpressionParser(normalize_v2_expression_text(text), line).parse();
}

// Copying Expression duplicates its arguments but not its pointer children.
// Rewriters must never acquire a mutable alias into an interned tree.
void detach_expression_children(Expression& expression) {
  for (auto* child : {&expression.index, &expression.expr, &expression.left, &expression.right}) {
    if (*child) {
      *child = std::make_shared<Expression>(**child);
      detach_expression_children(**child);
    }
  }
  for (auto& argument : expression.args)
    detach_expression_children(argument);
}

Expression detached_expression(Expression expression) {
  detach_expression_children(expression);
  return expression;
}

} // namespace

core::detail::CompilationMemo::Tree core::detail::try_parse_expression(
    const std::string& text, int line) {
  if (text.empty() || text.find_first_not_of(" \t\r\n\f\v") == std::string::npos)
    return {};
  auto* memo = CompilationMemo::current();
  if (memo) {
    const auto found = memo->expressions.find(text);
    if (found != memo->expressions.end())
      return found->second;
  }
  CompilationMemo::Tree tree;
  try {
    tree = std::make_shared<const Expression>(parse_uncached_expression(text, line));
  } catch (const ParseError&) {
    // Display fragments need not be expressions. Only probes reuse a miss.
  }
  if (memo)
    memo->remember(text, tree);
  return tree;
}

Expression parse_expression(const std::string& text, int line) {
  auto* memo = core::detail::CompilationMemo::current();
  if (!memo)
    return parse_uncached_expression(text, line);

  // Line numbers belong to diagnostics, not Expression. A failed probe
  // must be parsed strictly here to report the current caller's line.
  const auto found = memo->expressions.find(text);
  if (found != memo->expressions.end() && found->second)
    return detached_expression(*found->second);
  auto result = parse_uncached_expression(text, line);
  memo->remember(text, std::make_shared<const Expression>(detached_expression(result)));
  return result;
}

} // namespace mkpro
