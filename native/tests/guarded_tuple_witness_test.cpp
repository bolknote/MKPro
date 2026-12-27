#include "mkpro/core/compiler.hpp"
#include "mkpro/core/detail/compiler_analysis.hpp"
#include "mkpro/core/guarded_tuple_witness.hpp"
#include "mkpro/core/parser.hpp"
#include "mkpro/emulator/mk61.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>

namespace {
using namespace mkpro;
using tests::require;
const std::string sample = R"(program Cart {
  state {
    squares: packed
    before: packed
    probe: packed
    row: packed
    col: packed
    chosen_row: packed
    chosen_col: packed
    total: packed
  }
  loop {
    total = 12
    probe = cell_mask(1, 1)
    before = squares
    squares = bit_or(squares, probe)
    if before == squares {
      halt(-3)
    }
    else {
      account(-5)
      choose()
      squares = bit_or(squares, probe)
      account(2)
    }
    halt(total)
  }
  fn account(amount) {
    total += amount
  }
  fn choose() {
    row = 2
    col = 1
    unless frac(bit_and(squares, cell_mask(row, col))) {
      chosen_row = row
      chosen_col = col
    }
    else {
      halt(7)
    }
    probe = cell_mask(chosen_row, chosen_col)
  }
})";
std::string replace(std::string source, const std::string& from, const std::string& to) {
  const auto pos = source.find(from);
  require(pos != source.npos, "missing test anchor: " + from);
  return source.replace(pos, from.size(), to);
}
bool accepts(const std::string& src, bool decimal = false) {
  auto p = *parse_program(src).v2;
  inline_scalar_returns(p, true);
  const auto before = v2_program_to_json(p);
  const bool ok = core::factor_witnessed_bitmap_processors(p, decimal);
  if (!ok)
    require(v2_program_to_json(p) == before, "declining a candidate changed the program");
  return ok;
}
std::vector<int> bytes(const std::vector<ResolvedStep>& steps) {
  std::vector<int> out;
  for (const auto& s : steps)
    out.push_back(s.opcode);
  return out;
}
std::string play(const CompileResult& r, const std::string& initial) {
  emulator::MK61 m;
  if (r.setup_program) {
    require(m.load_program(bytes(r.setup_program->steps)).diagnostics.empty(), "setup must load");
    m.press_sequence({"В/О", "С/П"});
    require(m.run_until_stable(4000, 5).stopped, "setup must finish");
  }
  require(m.load_program(bytes(r.steps)).diagnostics.empty(), "main must fit stock ROM memory");
  for (const auto& v : r.preloads)
    m.set_register(v.register_name, v.value);
  m.set_register(r.registers.at("squares"), initial);
  m.press_sequence({"В/О", "С/П"});
  require(m.run_until_stable(10000, 5).stopped, "main must reach halt");
  return m.display_text();
}
void test() {
  // Check the numerical side conditions on real calculator arithmetic, not
  // host double. At the bank envelope even the largest permitted change
  // cannot move either endpoint by one internal mantissa unit.
  for (const auto& bound : {"1e30", "-1e30"})
    for (const auto& delta : {"1e11", "-1e11"}) {
      emulator::MK61 m;
      require(m.load_program({0x61, 0x62, 0x10, 0x43, 0x61, 0x63, 0x11, 0x50}).diagnostics.empty(),
              "bank envelope probe must load");
      m.set_register("1", bound);
      m.set_register("2", delta);
      m.press_sequence({"В/О", "С/П"});
      require(m.run_until_stable(1000, 5).stopped && std::stoi(m.display_text()) == 0 &&
                  m.read_register("1") == m.read_register("3"),
              "bank bound changed on ROM");
    }
  require(accepts(sample), "unconditionally terminating no-capture arm must admit the saved tuple");
  const auto separated = replace(sample, "chosen_row = row",
                                 "chosen_row = row\n      total += 0");
  require(accepts(separated), "a disjoint calculation must not destroy a pending component");
  require(!accepts(replace(separated, "total += 0", "chosen_row = 5")),
          "a killed first definition cannot complete a tuple");
  require(!accepts(replace(separated, "total += 0", "col = 3")),
          "the second operand must still be the one that was tested");
  require(!accepts(replace(separated, "total += 0\n      chosen_col = col",
      "col = 2\n      unless frac(bit_and(squares, cell_mask(row, col))) {\n"
      "        chosen_col = col\n      }\n      else {\n        halt(7)\n      }")),
          "components of two different admissions must never be joined");

  auto distributed = replace(separated, "before = squares",
                             "before = squares\n    chosen_col = 0");
  distributed = replace(distributed, "if before == squares {",
                        "chosen_row = 0\n    unless squares != before {");
  distributed = replace(distributed, "account(-5)", "chosen_col = 0\n      account(-5)");
  distributed = replace(distributed, "account(2)", "chosen_row = 0\n      account(2)");
  require(accepts(distributed), "independent moves and a complemented guard are legal");
  require(!accepts(replace(distributed, "chosen_row = 0\n    unless", "probe = 1\n    unless")),
          "cannot delay a union through a mask clobber");
  require(!accepts(replace(distributed, "chosen_col = 0\n      account", "total = 0\n      account")),
          "the worker cannot cross a write to its accumulator");
  auto pair = replace(sample, "account(-5)", "account(-5, row)");
  pair = replace(pair, "account(2)", "account(2, col)");
  pair = replace(pair, "fn account(amount)", "fn account(amount, extra)");
  require(accepts(pair), "shared continuations may have multiple inert arguments");
  require(!accepts(replace(pair, "account(2, col)", "account(2, squares)")),
          "a call argument cannot observe the moved update");
  auto zero = replace(sample, "account(-5)", "account()");
  zero = replace(zero, "account(2)", "account()");
  zero = replace(zero, "fn account(amount)", "fn account()");
  require(accepts(replace(zero, "total += amount", "total += 1")),
          "an update worker need not have a parameter");
  for (const auto& rhs : {"grid_wrap(7, 5)", "grid_norm(10, 8)"})
    require(accepts(replace(sample, "row = 2", std::string("row = ") + rhs)),
            "an exact residue must supply the actual scalar index");
  require(!accepts(replace(sample, "row = 2", "row = grid_norm(8, 8)")),
          "an exact residue outside the mask payload is still invalid");
  for (const auto& [a, b] : std::vector<std::pair<std::string, std::string>>{
           {"chosen_col = col", "chosen_col = row"},
           {"col = 1", "col = 5"},
           {"row = 2", "row = 8"},
           {"halt(7)", "total = 7"},
           {"probe = cell_mask(chosen_row, chosen_col)",
            "chosen_col = 3\n    probe = cell_mask(chosen_row, chosen_col)"},
           {"choose()\n      squares", "choose()\n      squares = 8\n      squares"},
           {"choose()\n      squares", "choose()\n      probe = 8\n      squares"},
           {"total += amount", "total += before"},
           {"total += amount", "squares = 8"},
           {"total += amount", "total = entered()"},
           {"chosen_col = col", "touch()\n      chosen_col = col"},
       }) {
    auto src = replace(sample, a, b);
    if (b.find("touch()") != b.npos)
      src.insert(src.rfind('}'), "  fn touch() {\n    squares = 8\n  }\n");
    require(!accepts(src), "unsound proof for: " + b);
  }
  std::ifstream file(std::string(MKPRO_WITNESS_REPO_ROOT) +
                     "/examples/tic-tac-toe-4x4.mkpro");
  const std::string actual{std::istreambuf_iterator<char>(file), {}};
  require(!actual.empty(), "missing game source");
  require(accepts(replace(actual, "if previous_occupied == occupied {",
                          "unless occupied != previous_occupied {"), true),
          "the checked entry may invert its predicate and exchange operands");
  require(accepts(replace(actual, "slot = x\n            best_y = y",
                          "slot = x\n            report = 0\n            best_y = y"), true),
          "a third independent store must not split an admitted coordinate pair");
  require(accepts(actual, true),
          "descending ranked scan must establish the retained tuple on both openings");
  require(!accepts(actual, false),
          "unknown keyboard words must not be assumed to yield finite decimal scores");
  require(!accepts(replace(actual, "best_score = mark_sign", "best_score = 0"), true),
          "a zero incumbent can bypass capture and the negative miss guard");
  require(!accepts(replace(actual, "best_y = y", "best_y = x"), true),
          "ranking alone cannot certify a partial tuple");

  CompileOptions options;
  options.disable_candidate_search = true;
  options.analysis = true;
  options.budget = 105;
  const auto original = compile_source(sample, options);
  options.witnessed_bitmap_processors = true;
  const auto candidate = compile_source(sample, options);
  auto bitmap =
      replace(replace(replace(sample, "cell_mask(1, 1)", "bit_mask(0)"),
                      "frac(bit_and(squares, cell_mask(row, col)))", "bit_has(squares, row)"),
              "cell_mask(chosen_row, chosen_col)", "bit_mask(chosen_row)");
  require(accepts(bitmap), "a saved index into a flat bitmap has the same admission invariant");
  require(!accepts(replace(bitmap, "row = 2", "row = 28")),
          "a bit past the seventh payload nibble is not a witness");
  require(!accepts(replace(bitmap, "bit_mask(chosen_row)", "bit_mask(chosen_col)")),
          "another scalar is not the selected bit");
  const auto flat = compile_source(bitmap, options);
  auto plain_options = options;
  plain_options.witnessed_bitmap_processors = false;
  const auto plain_flat = compile_source(bitmap, plain_options);
  const auto plain_distributed = compile_source(distributed, plain_options);
  const auto folded_distributed = compile_source(distributed, options);
  require(plain_distributed.implemented && folded_distributed.implemented &&
              std::ranges::any_of(folded_distributed.optimizations, [](const auto& o) {
                return o.name == "guarded-tuple-processor";
              }), "the interleaved source must actually use a shared worker");
  require(plain_flat.implemented, "untransformed flat bitmap must compile");
  for (const auto& [board, expected] :
       std::vector<std::pair<std::string, int>>{{"8", 9}, {"8.4", 7}, {"8.1", -3}}) {
    const auto ref = play(plain_flat, board);
    require(std::stoi(ref) == expected && play(flat, board) == ref,
            "plain and factored calls must test the actual bitmap, not a discarded stack word: " +
                board);
  }
  const auto numeric = compile_source(R"(program FourLevels {
    state {
      squares: packed
    }
    loop {
      halt(max0(squares, 1 - frac(2 - sqr(3 - abs(4 + squares)))))
    }
  })",
                                      plain_options);
  require(numeric.implemented && std::ranges::any_of(numeric.optimizations,
                                                     [](const auto& entry) {
                                                       return entry.name ==
                                                              "full-stack-late-operand";
                                                     }),
          "arithmetic-only fixture must exercise late recall");
  require(std::stoi(play(numeric, "8")) == 8 && std::stoi(play(numeric, "-8")) == 1,
          "Kmax must compare both original operands after a full-stack arithmetic expression");
  require(flat.implemented && std::stoi(play(flat, "8.4")) == 7 &&
              std::stoi(play(flat, "8")) == 9 && std::stoi(play(flat, "8.1")) == -3,
          "flat bit membership must preserve all three ROM outcomes");
  require(original.implemented && candidate.implemented, "both processor layouts must compile");
  require(std::ranges::any_of(candidate.optimizations,
                              [](const auto& o) { return o.name == "guarded-tuple-processor"; }),
          "positive ROM fixture must exercise the transformed layout");
  for (const auto& [board, expected] :
       std::vector<std::pair<std::string, int>>{{"8", 9}, {"8.1", -3}, {"8.01", 7}}) {
    const auto baseline = play(original, board), changed = play(candidate, board);
    require(play(plain_distributed, board) == baseline &&
                play(folded_distributed, board) == baseline,
            "independent transfers must preserve all three ROM exits: " + board);
    require(changed == baseline && std::stoi(changed) == expected,
            "ROM outcome mismatch for " + board + ": " + baseline + " / " + changed);
  }
  std::cout << "fixture main cells: " << original.steps.size() << " -> " << candidate.steps.size()
            << '\n';
  auto chain = replace(
      replace(replace(sample, "fn choose()", "fn choose(next_row)"), "row = 2", "row = next_row"),
      "choose()", "choose(2)");
  chain = replace(
      chain, "account(2)",
      "account(2)\n      choose(3)\n      squares = bit_or(squares, probe)\n      account(4)");
  require(accepts(chain), "all unchecked calls need independent live witnesses");
  require(!accepts(replace(chain, "choose(3)", "row = 3")),
          "an earlier admission cannot certify the next version of the board");
  options.witnessed_bitmap_processors = false;
  const auto old_chain = compile_source(chain, options);
  options.witnessed_bitmap_processors = true;
  const auto new_chain = compile_source(chain, options);
  require(old_chain.implemented && new_chain.implemented, "both multi-entry variants must compile");
  require(new_chain.steps.size() < old_chain.steps.size(),
          "sharing checked and admitted calls should shorten the multi-entry fixture: " +
              std::to_string(old_chain.steps.size()) + " -> " +
              std::to_string(new_chain.steps.size()));
  for (const auto& [board, expected] : std::vector<std::pair<std::string, int>>{
           {"8", 13}, {"8.1", -3}, {"8.01", 7}, {"8.001", 7}}) {
    const auto ref = play(old_chain, board), out = play(new_chain, board);
    require(out == ref && std::stoi(out) == expected,
            "multi-entry ROM outcome for " + board + ": " + out + " / " + ref);
  }
  std::cout << "multi-entry main cells: " << old_chain.steps.size() << " -> "
            << new_chain.steps.size() << '\n';
  // Ordinary size search, with no forced lowering options: it must actually
  // select the candidate and the selected program must run in stock ROM.
  std::string suffix = "account(3)";
  // Use distinct two-digit amounts so sharing wins over the cheaper
  // direct layout that can reuse every row literal as its own amount.
  for (const auto& [row, amount] : {std::pair{4, 4}, {5, 11}, {6, 12}}) {
    suffix += "\n      choose(" + std::to_string(row) +
              ")\n      squares = bit_or(squares, probe)\n      account(" + std::to_string(amount) + ")";
  }
  CompileOptions automatic;
  automatic.analysis = true;
  automatic.budget = 105;
  const auto selected = compile_source(replace(chain, "account(4)", suffix), automatic);
  require(selected.implemented && selected.steps.size() <= 105 &&
              std::ranges::any_of(selected.optimizations,
                                  [](const auto& o) { return o.name == "guarded-tuple-processor"; }),
          "ordinary size search must use the admission proof without a forced option");
  for (const auto& [board, expected] :
       std::vector<std::pair<std::string, int>>{{"8", 39}, {"8.1", -3}, {"8.00001", 7}})
    require(std::stoi(play(selected, board)) == expected, "selected stock ROM outcome: " + board);
}
} // namespace
int main() {
  try {
    test();
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
