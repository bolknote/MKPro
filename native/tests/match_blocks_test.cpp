#include "mkpro/compiler.hpp"
#include "mkpro/core/parser.hpp"

#include "test_support.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace mkpro::tests {

namespace {

CompileResult compile_budget_999(const std::string& source) {
  CompileOptions options;
  options.budget = 999;
  return compile_source(source, options);
}

void require_clean_compile(const CompileResult& result, const std::string& context) {
  require(result.implemented, context + " should compile");
  for (const Diagnostic& diagnostic : result.diagnostics) {
    require(diagnostic.severity != DiagnosticSeverity::Error,
            context + " should not report errors: " + diagnostic.message);
  }
}

void require_parse_throws_contains(const std::string& source, const std::string& fragment) {
  try {
    (void)parse_program(source);
  } catch (const ParseError& error) {
    require(std::string(error.what()).find(fragment) != std::string::npos,
            "parse error should contain '" + fragment + "', got '" + error.what() + "'");
    return;
  }
  require(false, "parse_program should throw containing '" + fragment + "'");
}

} // namespace

void match_blocks_match_typescript_contract() {
  const std::string block_source = R"mkpro(
program Test {
  state {
    key: packed = 0
    score: counter 0..99 = 0
    lives: counter 0..9 = 3
  }

  loop {
    pause(score)
    key = read()
    match key {
      1 => {
        score += 10
        lives -= 1
      }
      2 => score += 1
      otherwise => lives -= 1
    }
  }
}
)mkpro";

  const std::string helper_source = R"mkpro(
program Test {
  state {
    key: packed = 0
    score: counter 0..99 = 0
    lives: counter 0..9 = 3
  }

  fn big_win() {
    score += 10
    lives -= 1
  }

  loop {
    pause(score)
    key = read()
    match key {
      1 => big_win()
      2 => score += 1
      otherwise => lives -= 1
    }
  }
}
)mkpro";

  const CompileResult block = compile_budget_999(block_source);
  const CompileResult helper = compile_budget_999(helper_source);
  require_clean_compile(block, "match block action");
  require_clean_compile(helper, "match helper action");
  require(block.steps.size() <= helper.steps.size(),
          "block match action should not be more expensive than helper idiom");

  require_clean_compile(compile_budget_999(R"mkpro(
program Test {
  state {
    key: packed = 0
    score: counter 0..99 = 0
  }

  loop {
    pause(score)
    key = read()
    match key {
      1 => {
        if score > 50 {
          score = 0
        }
        else {
          score += 5
        }
      }
      otherwise => score += 1
    }
  }
}
)mkpro"),
                        "nested control flow in match block");

  require_clean_compile(compile_budget_999(R"mkpro(
program Test {
  state {
    key: packed = 0
    score: counter 0..99 = 0
    lives: counter 0..9 = 3
  }

  loop {
    pause(score)
    key = read()
    match key {
      1 => score += 1
      otherwise => {
        lives -= 1
        score = 0
      }
    }
  }
}
)mkpro"),
                        "otherwise match block");

  require_clean_compile(compile_budget_999(R"mkpro(
program Test {
  state {
    key: packed = 0
    score: counter 0..99 = 0
  }

  fn bonus(k) {
    match k {
      1 => {
        return 10
      }
      otherwise => return 1
    }
  }

  loop {
    pause(score)
    key = read()
    score += bonus(key)
  }
}
)mkpro"),
                        "return inside match block case");

  const ProgramAst range_program = parse_program(R"mkpro(
program Test {
  key = read()
  match key {
    1..3 => score += 1
    4, 6..7 => score += 2
    otherwise => score = 0
  }
  pause(score)
}
)mkpro");
  const auto& cases = range_program.v2->body.at(1).cases;
  const auto& range = cases.at(0).ranges.at(0);
  const auto& pair = cases.at(1).ranges.at(0);
  require(range.min == 1 && range.max == 3 &&
              cases.at(1).values == std::vector<std::string>{"4"} &&
              pair.before_value == 1 && pair.min == 6 && pair.max == 7,
          "preserve short ranges and their source order for the integer test");
  require_clean_compile(compile_budget_999(R"mkpro(
program Test {
  key = read()
  match key {
    1..3 => score += 1
    4, 6..7 => score += 2
    otherwise => score = 0
  }
  pause(score)
}
)mkpro"),
                        "match case ranges");

  require_parse_throws_contains(R"mkpro(
program Test {
  key = read()
  match key {
    3..1 => score += 1
    otherwise => score = 0
  }
  pause(score)
}
)mkpro",
                                "must be ascending");

  require_clean_compile(compile_budget_999(R"mkpro(
program Test {
  state {
    key: packed = 0
    score: counter 0..99 = 0
    lives: counter 0..9 = 3
  }

  loop {
    pause(score)
    key = read()
    match key {
      1..3 => {
        score += 1
        lives -= 1
      }
      otherwise => score = 0
    }
  }
}
)mkpro"),
                        "range match block body");
}

} // namespace mkpro::tests
