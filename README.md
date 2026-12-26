# MK-Pro

`mk-pro` is a native C++ CLI translator from the MK-Pro language to Elektronika
MK-61 program listings.

The repo also contains a standalone pure-JavaScript MK-61 emulator used for
smoke/regression checks. The `mk61` machine model is the authoritative execution
model for optimizer proofs, including documented, undocumented, and dark-entry
machine behavior.

## Build

Requires CMake ≥ 3.25 and a C++20 compiler (Clang, GCC, or MSVC).

```sh
cmake --preset release
cmake --build --preset release
```

The CLI binary is produced at `build/release/native/mkpro-native`.

## Run

```sh
build/release/native/mkpro-native compile examples/basic.mkpro --out listing
build/release/native/mkpro-native compile examples/basic.mkpro --out hex
build/release/native/mkpro-native compile examples/basic.mkpro --out dot
build/release/native/mkpro-native compile examples/basic.mkpro --out json
build/release/native/mkpro-native explain examples/tiny-game.mkpro
```

The CLI shape is:

```sh
mkpro-native compile file.mkpro --out listing|hex|mk61s|dot|json|keys|all
mkpro-native explain file.mkpro
```

Flags:

- `--delivery manual|loader|hex` (default `manual`) controls opcode delivery
  metadata for listings.
- `--out mk61s` prints MK-61s mini terminal hex rows. Without generated setup,
  rows are `hout`-compatible `0000 HEX...` chunks of up to 24 commands. With
  generated setup, output is a pasteable terminal script: optional angle-mode
  `kbd` for `expected_mode(...)`, setup `hin` rows, `run`, then main-program
  `hin` rows. In this format, generated `expected_mode(...)` guards are replaced
  by the terminal `kbd` command.
- `--out keys` prints a bare press/input stream, including generated setup when
  the program needs one.
- `--out dot` prints a Graphviz DOT execution graph for the compiled MK-61
  bytecode. Pipe it to stable Graphviz file renderers such as `dot -Tsvg` or
  `dot -Tpng`; the default graph style uses a dark background for terminal
  image previews. Terminal renderers such as `kitty` and `vt` emit terminal
  control sequences and only work in compatible terminals with direct stdout.
- `--budget N` overrides the selected profile's official program window
  (105 cells for default `mk61`, 112 for `mk61s-mini-expand`). Hard error if
  exceeded.
- `feature mk61` is the default and may be omitted. `feature mk61s-mini-expand`
  in the source enables the expanded MK61S_MINI
  profile with direct `Rf` access through `4F`/`6F` and 112 official program
  cells `00`..`B1`. `--feature mk61|mk61s-mini-expand` is also available as a
  CLI override for experiments and tooling.
- `--analysis`, `--strict` and various optimizer toggles (e.g.
  `--return-stack-script`/`--no-return-stack-script`) are also available; see
  `mkpro-native` with no arguments for the full usage.

## MK-Pro Language

MK-Pro is a single V2 language for game/application intent. Programs describe
state, reads, display output, loops, and functions. The compiler decides
whether that becomes registers, stack scheduling, address constants, dark
entries, overlays, X2/display bytes, or other MK-61 tricks.

```rust
feature mk61s-mini-expand

program TinyGame {
  board field(0..9, 0..9)

  state {
    player: coord(field) = 1
    food: counter 0..9 = 5
  }

  fn score(a, b) {
    return a * b + food
  }

  fn main() {
    pause(player, ".", score(player, food))
  }

  loop {
    main()
    key = read()

    match key {
      2 => apply_step(10)
      8 => apply_step(-10)
      4 => apply_step(-1)
      6 => apply_step(1)
      otherwise => game_over()
    }
  }

  fn adjust_position(pos, step) {
    return pos + step
  }

  fn apply_step(delta) {
    player = adjust_position(player, delta)
    main()
  }

  fn game_over() {
    halt(0)
  }
}
```

The compiler always uses the `mk61` machine model and automatic proofs to select
the strongest proved tactics: indirect flow, branch removal, shared tails,
code/data overlay, X2/`ВП`, display-byte packing, hexadecimal mantissa data,
R0 edge cases, and Danilov-style error-stop idioms when the source semantics
allows them. Super-dark FA..FF dispatch is modeled, but it is selected only
when the layout proves the entry/continuation cells and the dispatch register's
FA..FF selector value.

All top-level `examples/*.mkpro` programs are runnable MK-Pro programs. They cover:

- `examples/99-bottles.mkpro`: compact text/count display demo.
- `examples/basic.mkpro`: minimal input/output and arithmetic.
- `examples/alaram.mkpro`: cockpit interceptor port that fits the original.
- `examples/cave-sketch.mkpro`: compact cave sketch with generated board movement.
- `examples/cave-treasure.mkpro`: high-level Treasure Cave port that fits the
  original without raw code.
- `examples/dangerous-loading.mkpro`: ferry/loading game whose natural default
  command branch compiles smaller than the original.
- `examples/dungeon.mkpro`: Lord_BSS corridor dungeon port that fits the original.
- `examples/e-94-digits.mkpro`: Anvarov e-digit calculation port.
- `examples/clock.mkpro`: compact HH:MM clock/chime loop restored from a known
  reference program.
- `examples/fox-hunt-100.mkpro`: Anvarov 10x10 Fox Hunt port.
- `examples/fox-hunt-mk61.mkpro`: MonatkoDenis MK-61 Fox Hunt port with a
  generated setup program and row/column/diagonal bearing clues.
- `examples/functions-demo.mkpro`: value-returning function composition demo.
- `examples/game-100-pig.mkpro`: Anvarov dice game port that fits the original.
- `examples/human.mkpro`: small counter game used as syntax smoke test.
- `examples/jack-pot.mkpro`: converted Lord_BSS pmk151 "Jack Pot" game with
  angle-mode dependent jackpot flow.
- `examples/labyrinth777.mkpro`: Anvarov Labyrinth777 port with source-style
  row/floor display, centered command algebra, and negative-energy loss stop.
- `examples/lunar.mkpro`: numeric landing game with counters and touchdown rules.
- `examples/minesweeper-9x7.mkpro`: Lord_BSS Sapper port whose 9x7 paper-board
  probes match the original 104-cell listing.
- `examples/minesweeper-9x9.mkpro`: Anvarov Minesweeper port using shared
  board-hit helpers and fitting the original.
- [Nekromant](examples/nekromant.mkpro): Anvarov's game fits in 104 cells on a
  stock MK-61, with a separate 51-cell setup program.
- [Lazarev's submarine](examples/podvodnaya-lodka-lazarev.mkpro) uses 105 cells
  and a separate 85-cell installer. The angle switch controls diving and surfacing.
- [Raja Yoga](examples/raja-yoga.mkpro) fits Anvarov's eight stages in 97 cells.
  See [how to read the display and play](examples/README.md#raja-yoga).
- `examples/rambo-iii.mkpro`: Lord_BSS Rambo-III three-front defense port that
  now fits the original 105-cell MK-61 budget without raw code.
- `examples/sea-battle.mkpro`: board/cell-set game port that fits the original.
- [4x4 tic-tac-toe](examples/tic-tac-toe-4x4.mkpro): both openings share a
  105-cell stock MK-61 listing. Use `--ordinary-decimal-input`; see the
  [setup and keyboard instructions](examples/README.md#4x4-tic-tac-toe).
- `examples/treasure-hunter-2.mkpro`: Anvarov Treasure Hunter 2 port with nine
  generated floors, ladders, holes, and exit behavior.
- `examples/tiny-game.mkpro`: tiny menu-style loop.
- `examples/wumpus.mkpro`: Hunt the Wumpus port that fits the MK-61 window.

`examples/pending-optimizer/` is reserved for ports that lower through ordinary
IR but are still too large for MK-61 or their reference. There is no separate
pending-lowerers bucket: source-level queries must either lower or fail as
ordinary compiler bugs.

## Documentation

MK-61 reference and programming notes live in [`docs/`](./docs/README.md).
Start with [docs/01-programming.md](./docs/01-programming.md) for RPN basics,
then follow the reading order in [docs/README.md](./docs/README.md).

## Development

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
# or the release gate:
cmake --preset release && cmake --build --preset release && ctest --preset release
```

Sanitizer presets `asan-ubsan` and `tsan` are also available. The native test
suite covers the parser, the opcode catalog, V2 lowering, IR passes, example
program reports, and emulator-equivalence facts.

For a reproducible check of generated MK-Pro programs against the JavaScript
ROM emulator, run the [language fuzzer](./tests/emulator/README.md#mk-pro-language-fuzzer).

## Status

- `match` lowers to a `dispatch`: the discriminant is evaluated once and the
  compiler selects the cheapest residual compare-chain or scratch-register
  lowering for the cases.
- Conditional branches follow the MK-61 convention "true falls through, false
  jumps to the address".
- Peephole optimization for redundant `X->П r ; П->X r` pairs at synthetic
  boundaries in compiler-generated lowering.
- MK-Pro lowers high-level `program`, `state`, `loop`, `read`, `match`,
  `pause`, counter updates, and function calls through ordinary compiler IR.
- JSON reports include IR stats, layout cell roles, candidate lowerings, and
  a budget summary.
- JSON/explain reports include an automatic optimizer capability matrix:
  active rules, considered candidates, and planned verifier hooks for
  Danilov-era MK-61 quirks.
- Const expressions detect simple cycles.
- Implicit allocation for an undeclared assign/ask target produces a warning,
  not a silent allocation.

## Layout

- `native/src/main.cpp` — CLI argument parsing and output dispatch
- `native/src/core/` — parser, compiler, IR passes, layout, and formatting
  (listing, hex in 8-byte columns, JSON, explain)
- `native/include/mkpro/` — public headers (opcode catalog, result types)
- `native/tests/` — native test suite (run via `ctest`)
- `tests/emulator/` — standalone pure-JavaScript MK-61 microcode model
  (`mk61.cjs` + `rom.cjs`) used as the authoritative execution model and for
  smoke tests.
