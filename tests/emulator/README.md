# MK-61 headless emulator

This test helper is based on the JavaScript emulator published at:

<https://mk-61.moy.su/emulator.html>

Downloaded/extracted on 2026-05-27. The source page contains UI for several
devices; this folder keeps only the MK-61/MK-54-class calculator core needed for
tests:

- `rom.cjs` - ROM tables copied mechanically from `const ПЗУ`.
- `mk61.cjs` - headless `MK61` wrapper around the ИР2/ИК13 microcode model.
- `lordbss.cjs` - parser for local manifest-relative `games/<section>/*.txt`
  listings and the original Lord_BSS HTML tables.
- `smoke-games.cjs` - smoke check against a few downloaded game pages,
  including the local Treasure Cave demo fixture.

Basic use:

```js
const { MK61 } = require('./tests/emulator/mk61.cjs');

const calc = new MK61();
calc.loadProgram('00.Сx 01.1 02.2 03.+ 04.С/П');
calc.press('В/О');
calc.press('С/П');
calc.runUntilStable();
console.log(calc.displayText());
```

The wrapper exposes calculator-style operations:

- `press(key)` / `press(x, y)` - press a key by name or matrix coordinates.
- `inputNumber(value)` - enter a number through keys.
- `loadProgram(textOrCodes)` - load mnemonic text or numeric opcodes.
  Addressed listings with one `00<TAB>command` line per step are supported.
- `setRegister(register, value)` / `readRegister(register)` - seed/read memory
  and stack registers without going through the keyboard.
- `runFrames(n)` / `runUntilStable()` - advance the microcode clock.
- `displayText()` / `displayCells()` - inspect the display without any DOM.

## MK-Pro source interpreter and differential fuzzer

The [source interpreter](mkpro_reference/) parses MK-Pro independently. The
native runner compiles the same source twice and runs each listing on a fresh
calculator. Use Python 3.10 or later. No third-party Python packages are needed.

```sh
cmake --preset release
cmake --build --preset release --target mkpro_semantic_runner
runner="$PWD/build/release/native/mkpro_semantic_runner"
MKPRO_SEMANTIC_RUNNER="$runner" python3 -B tests/emulator/test_mkpro_semantics.py
python3 tests/emulator/mkpro-semantics.py fuzz --runner "$runner" \
  --count 20000 --quota 8 --seed 26123207 --jobs 8 --out build/check-semantics
```

The default run writes a summary to `build/check-semantics/statistics.json`
and gives each phase its own directory.

| Phase | Input | Coverage |
|---|---|---|
| `regressions` | Saved sources, keys and expected diagnostics | All pinned cases in both modes |
| `metamorphic` | Equivalent program variants | At least `--quota` pairs per relation (default 8) |
| `fresh` | Random programs with distinct shapes | Exactly `--count` new shapes after exclusions |

With `--quota 8` the second phase checks 1,312 pairs across 164
relations. One template contributes two pairs, giving 1,304 base programs.
These checks include changing where a keyboard answer is consumed,
reusing equal operands, comparing two forms of a displayed field, and
replacing a fixed bound or divisor in a loop of random draws. For a
stream the comparison covers every pause and the cumulative draw count.
The corpus also compares two addresses in one array with a temporary
copy, a read inside a label with a conditional read, an extended product
with its expected sign, and two half fields with a fixed-width field.
Series include shifted and scaled rolls, divisors passed through a
function, and unchanged fields used as thresholds. Pinned 96-roll
traces check both variants against the reset ROM sequence.

Only the third phase uses `--exclude`. A reused template still receives
its mandatory checks. Any failure or shortfall in `under_quota` makes
the combined run fail. To run one phase, add `--phase regressions`,
`--phase metamorphic` or `--phase fresh`. Single phases, replay, alternate
inputs and specific generator indices write directly into `--out`.
Use the seed and index for fresh cases. Replay the saved JSON for other
phases because their indices are local to the corpus.

For a custom build directory, pass the corresponding runner path. Omit
`MKPRO_SEMANTIC_RUNNER` to test only the interpreter and generator. To replay
a failure, supply its generator index or the saved source corpus.

```sh
python3 tests/emulator/mkpro-semantics.py fuzz --runner "$runner" \
  --seed 26122917 --index 1599 --out build/one-case
python3 tests/emulator/mkpro-semantics.py fuzz --runner "$runner" \
  --replay build/check-semantics/fresh/cases.jsonl --out build/recheck
python3 tests/emulator/mkpro-semantics.py fuzz --runner "$runner" \
  --replay tests/emulator/fixtures/mkpro-semantics.json --out build/regressions
python3 tests/emulator/mkpro-semantics.py fuzz --runner "$runner" \
  --vary-inputs build/check-semantics/fresh/cases.jsonl --out build/other-inputs
python3 tests/emulator/mkpro-semantics.py fuzz --runner "$runner" \
  --phase fresh --exclude build/check-semantics/fresh/cases.jsonl --seed 26122917 --count 20000 --out build/fresh
```

The [regression corpus](fixtures/mkpro-semantics.json) stores exact sources
and inputs across generator changes. The unit tests check their expected
answers even when the ROM runner is unavailable. Replay derives expected
observations from the source again. A negative case carries a `diagnostic`
substring that must occur in both compiler errors. A crash or an unrelated
error fails the case.

Each row of `cases.jsonl` contains source, keyboard inputs, draws, the
independently calculated observations and both ROM results. The index is
stable across worker counts. It can exceed the requested count because
literal-only variations of earlier programs are skipped before testing.
`failures.json` contains every failed row, including reference exceptions,
build errors, timeouts and size overflows. `statistics.json` records coverage
and compiled sizes. A mismatch makes the process exit with a nonzero status.

Some cases include a second program under `variants`. The generator constructs
equivalent sources with the same keys and draws, for example `!(n % 2)`
and `n % 2 == 0` after a roll in `1..9`. Each source runs independently
on the interpreter and in both ROM modes. The runner compares the two
reference traces and each pair of ROM traces as well. A difference in
stop kind, keyboard answer, displayed value or cumulative draw count fails
the case. A standalone input stop has no specified display.

Replay reads the saved sources for both sides. The `relations` object holds
the variant results. In `statistics.json`, `total` counts distinct input
cases and `pairs` counts additional variants. The `metamorphic` counters
break the pairs down by relation. A saved corpus from before the addition
of `variants` still runs as ordinary differential tests.

The generated subset has deterministic visible results, including programs
with a random draw. The driver models the actual keyboard sequence, including
`Сх` before an answer. It checks each requested screen through the final
halt. The stopped program counter identifies the executed stop in the
compiler's listing, including its resumable or terminal disposition. A ROM
counter checks the cumulative number of random draws at each stop.
The `roll-sequence` family also compares values derived from the first
three integer rolls after reset. The `rom-series` cases check up to 96
successive rolls through scalar copies, array slots and function calls.
They cover shifted thresholds, immutable divisors and boolean conversions.
The `storage` pairs also compare indirect and literal writes, keyboard
answers, mask words, display widths and bounded terminal queries. Other families
combine input with joins, labels, unary operations, calls and loop headers.
Static diagnostics have separate negative tests so rejected source cannot
count as a successful generated program.

`--vary-inputs` reuses generated boundary programs with alternate keyboard
answers and matching draw streams. Each rerun keeps its original index.
Repeat `--exclude` to skip structures from several earlier corpora.
See the [semantic checks](../../docs/mkpro-semantics.md) for boundaries.

## MK-Pro language fuzzer

Run this optional check from the repository root with Node.js.
The first command tests the generator, reference evaluator and emulator driver
without a compiler. The remaining commands build the CLI and check 10,000
distinct programs.

```sh
node --test tests/emulator/mkpro-fuzz.test.cjs
cmake --preset release && cmake --build --preset release --target mkpro-native
node tests/emulator/mkpro-fuzz.cjs --expanded --seed 61020 --count 20000 --jobs 4
```

The generator builds small expression trees and bounded `for` loops. A separate
JavaScript evaluator computes the expected displays from those trees.
It models truncating division, signed remainder, comparisons, short circuits,
left-to-right calls, updates, `break` and `continue`. A generated `tick()` increments
`n` and returns its new value. Programs with `pause` also show `n` or the loop
index after resuming. This checks side effects even when the first value is correct.
The generator avoids approximate math, zero divisors and random input.

`--expanded` adds trees with five or six operations, nested calls to the same
function, exact fractional values, small powers written with both `^` and
`**`, variable divisors, array and group updates, and nested loops. An indexed
update may change the index while computing its right operand. The evaluator
determines the original target first and checks the final call count. The
decimal cases use quarters and small powers that fit the eight-digit mantissa.
Scientific notation is compared exactly, including values below one.

The expanded corpus also combines 20 cases in the `composition` family.
These check an indirect write after a function changes a different slot,
a copied input used by a loop, and a displayed value passed through nested
calls. Shared input functions and `match` prompts check how many times the
player has to resume. Board probes shift the origin, transpose lines and
translate the first draw to a decimal coordinate. For `grid_norm`, parity
and integer division the oracle transforms twelve consecutive cold-start
rolls, so a repeating generator cannot pass on the first display alone.
The last five cases assert cell limits and replay the compiled expression
with different inputs. Use `--expanded --seed 261259 --start 12 --count 1`
to replay a single case.

The `preservation` family adds 20 variants. It checks input across a
conditional update or a pause, repeated reads of the same array slot,
fixed exponents, and prompts shared by all branches. It also checks
operands around a draw, a bit mask or a board count, and the width of
a function result in a display. For copied rolls it checks eight pairs
of parity and value after a cold start. Five arithmetic variants enforce
cell limits and replay the compiled program with other inputs. Use
`--expanded --seed 26122761 --start 15 --count 1` to replay one case.

Scalar functions return comparisons or signed remainders. The generator
calls each function once or twice to cover inlining and shared calls.
Multi-way `match` cases mix small integers, powers of ten and labels below
`1E-12`. The oracle compares each label with the original selector.
A companion uses `read()` so the compiler must dispatch at runtime. It
adds `1` and `0.99999999` in either order, replays every label and checks
that `0.99999998` falls through to `otherwise`.

The normalization cases use integer remainder on large positive and negative
inputs and check both `grid_norm` and `grid_wrap`. Some programs also call
a local `fn` that uses `frac` on a rounded quotient. The oracle computes
the surviving decimal digits independently and checks both results on
the same calculator, including repeated calls.

Some programs have an invalid companion that changes a square root,
a divisor or a constant argument of `sum`, `grid_norm` or `digit_at`.
The runner checks for the corresponding diagnostic in both modes for
a flag, counter, bank index or duplicate label.

Keyboard expressions check repeated constants, a pair of reads, updates,
inlined functions and the arguments of `digit_set`, `eq_any` and `near_any`.
Each case pauses on the calculated value and then displays the initial
literal to check that both stops survive optimization.

Two slots in each group of twenty expanded cases exercise seven additional
families. Counter updates cross either limit and check a Boolean value,
a clamp and a branch. Companion programs reach zero from a positive
range or exceed the upper limit by more than one. Mixed-case calls
check the same input order as their lowercase counterparts.
Alignment cases compare a register and a literal
near a power of ten in both operand orders. The evaluator counts integer
ticks at the precision of the larger operand, including half-tick ties.
Decimal preload cases replay the same eight-digit fraction through the
installer. Initializer chains read a literal or a single deterministic
draw, sometimes using an intermediate only in setup. The remaining cases
call a square function twice or add two offsets with `sum`. The size
snapshot tracks each spelling independently.

Another slot checks remainders after crossing a counter bound, comparisons
in both a display and a branch at a decimal rounding boundary, and branches
that consume one or two keyboard inputs. Two-input comparisons also replay
`10` and `9.9999995` in both orders against the same code. Initializers read an earlier bank
element or use a draw in a macro. The runner counts draw instructions in
these straight-line installers. A pair of programs shows the same number
twice, using a literal or a constant expression for the first stop. The
runner checks both stop instructions to catch an accidental restart at
address 00. Other probes assign a counter before cancelling offsets or using `sum`.

Precision cases add a small integer to a power of ten large enough to
discard it on the MK-61. The expected result follows from the grouping.
Paired screens compare `a + (b - c)` with `a - -(b - c)` and the corresponding
subtractions. Other cases reuse one rounded constant as an array index,
dividend, exponent, `for` step and `match` bound. One variant uses
`int(1 / 7 * 7)`, which truncates the MK-61 product `0.99999998` to zero.

Each threshold case also runs a second program on the opposite side of the
boundary. This catches unconditional stops even when the first input gives
the expected value. Failures save the second source as `case-N.opposite.mkpro`.
The branch results include values as small as `1E-17`. The runner reads
manual register assignments from the printed setup block or checks the
installer bytes against the setup listing before running them. An omitted
register fails the case even if it is present in the JSON report.

Programs using `step` or `preview_value` in the new families also have
an invalid companion. Both compilation modes must diagnose a step that
rounds to zero or a function named `preview`. A failure saves the companion
as `case-N.invalid.mkpro` alongside the valid program and the report.

Other cases declare unused functions named `sign` or `frac` around a bounded
move, or count bits in masked decimal words. The bit oracle works on the
original digits and includes 8, 9, leading zeroes and partial masks.

The expanded generator also produces pairs of equivalent programs. Each one
is checked against the evaluator independently. The pairs compare computed
`match` labels with a saved selector and an `if`, a `flag` or `counter 0..1`
with a `packed` field, and a uniform array initializer with a literal list.
The tests check which calls ran and read back untouched array entries.
Other cases exercise bounded `while` loops, adding and removing cells on a
one-dimensional board, and membership on rectangles with different origins
and dimensions. The expected membership depends only on whether the two
coordinates are equal. Input cases cover consecutive `read()` calls and
prompts ending in `pause()` inside one or two function calls. For each read
the runner waits for a stop, enters a digit through the emulator keyboard
and resumes the program. An extra stop changes the observed result.

The expanded corpus also covers twenty boundary cases. These include repeated
draws after `int`, input order in a calculation or condition, counter array
updates, close decimal operands of `min`, `max` and `match`, and logical
constants with inexact division. The installer cases check exponent signs,
long mantissas, declaration order and preserved operands. Each invalid exponent
has a valid companion. The raw blocks exercise repeated inputs, a full stack,
reused labels and braced mnemonics. Two digit programs replay a zero input and
check absolute size limits of three and six cells, including the two input
stops. The singleton draw test also counts `К СЧ` in the listing.

Twenty more scenarios combine operations that can interfere with one another.
They read back both array slots after an indexed update and count draws in list
initializers and board coordinates. Nested installer formulas exercise the
four-level stack. The tests also check negative bases, named decimal labels,
a single mark on a line, prompt stops across calls, automatic display widths
and exponent limits without an explicit `E`. The remainder tests compare eight
successive rolls against the unmodified ROM sequence, both directly and
through a field, zero comparison or offset. A prompt also precedes a discarded
answer to ensure the following call still asks for input. Four pairs of digit
inputs exercise equality and both orderings. The limits for `max - min`,
overwriting the same digit, consecutive `eq_any` labels and strict inequalities
are 8, 5, 12 and 9 cells respectively, including both reads and the final stop.

The original mode keeps its seed and index mapping. Expanded runs skip duplicate
sources and keep drawing until they have the requested count. Each worker runs
its own ROM so that a lengthy execution cannot stall another compiler process.

Each program compiles with `--strict` both normally and with
`--disable-candidate-search`. Each result runs on a fresh MK-61 emulator with its
own setup program or preloaded registers. Use `--compiler PATH` or `MKPRO_NATIVE`
to select a particular build. Run `--help` for the other options.

The seed and zero-based case index determine the program independently of
worker count. To replay case 385 and try to simplify the failing expression, run

```sh
node tests/emulator/mkpro-fuzz.cjs --seed 61 --start 385 --count 1 --shrink
```

Include `--expanded` when replaying a failure from the expanded corpus.
For example, cases 3700 and 3701 check an inverted Boolean assignment after
a call that changes the selector.

```sh
node tests/emulator/mkpro-fuzz.cjs --expanded --seed 61 --start 3700 --count 2 --shrink
```

On failure the runner prints a new directory under `build/language-fuzz/`
(override with `--out DIR`). It saves the source, a JSON report for each case
and a run summary. The reports include the expected displays and each mode's
actual displays, keyboard inputs, opcodes and preloads or compiler diagnostics. When possible,
`--shrink` also saves a smaller `.reduced.mkpro` with the same expected call
count and failing display position, first diagnostic, execution failure
(including a missing stop or frame limit) or size overrun in each mode.
It can simplify expressions, selectors, labels, array accesses and input
digits, shorten loops and remove individual `break` and `continue` statements.
Keep the original source for regression tests because simplification can change
the cause.

The runner checks that successful builds fit the MK-61's 105 cells. Use
`--budget N` to request and verify a smaller limit. Both a compiler rejection
with `BUDGET_EXCEEDED` (`budget`) and a published listing above the limit
(`overrun`) fail the run. The emulator never receives a truncated program.

To compare sizes across builds, save a snapshot before changing the compiler,
rebuild, then use the same generator, seed, start, count and budget.

```sh
node tests/emulator/mkpro-fuzz.cjs --expanded --count 100 --write-sizes build/before.json
node tests/emulator/mkpro-fuzz.cjs --expanded --count 100 --baseline build/before.json
```

Each snapshot contains the generated sources, keyboard inputs and main listing sizes for
both modes. A case that failed its reference check has a null size for that
mode. A larger listing for any previously passing case fails as `growth`,
even when the total shrinks. A missing case, different source or different input invalidates
the comparison.

The final JSON line counts outcomes separately for each mode and counts each
failing case once. Exit status 1 means a failure or no passing cases in at
least one mode. Invalid options and missing executables return 2.

## Other emulator checks

Smoke run:

```sh
node tests/emulator/smoke-games.cjs
```

BRP-4 ROM games and recreational programs:

```sh
node tests/emulator/brp4-games.cjs
node tests/emulator/brp4-source.cjs /path/to/BRP4-2.BIN
```

Checks 15 delivered listings against the original ROM-byte fixture and declared
torpedo repairs. Uses every card's keyboard setup, also after filling registers
with unrelated values. Covers complete Bashe, Wythoff and three-heap Nim
examples, number-guess grades, lucky tickets, all 31 day seeds and warm restarts
for both lottery generators, the sequential Life field model, full maze
backtracking, submarine descent/ascent and emergency recovery, landing fuel
exhaustion and race penalties. Complete ten-shot torpedo games test a hit,
miss and escaping target on the final shot.

The separate source check takes a complete ROM downloaded from the pinned URL
in the [import audit](../../docs/29-brp4-games-import.md). It verifies the whole
file hash, extracts all 20 source addresses and checks 14 unchanged listings,
the declared torpedo patch, five existing duplicates and catalog metadata.

Original Shapiro–Boyko book programs (1989):

```sh
node tests/emulator/shapiro-boyko-1989.cjs
```

Checks three unchanged printed listings: Bochonok, Missionaries and Cannibals,
and the Game 5 sliding-puzzle helper. Source-byte fixtures retain the book URL,
DjVu checksum, printed page numbers and command codes. Each card's keyboard
setup is exercised after unrelated register values. Covers the printed examples
in all angle modes, 96 complete barrel games across all 16 initial positions,
the reachable legal river-crossing graph and complete crossings with restarts.
Game 5 is checked against an independent physical-board graph: all 120 starting
positions with empty cell 6, 60 solutions, 60 impossibility reports, legal moves,
continuation prompts and repeated use of the same move table. These are original
programs; the source's reliance on the human to validate input is preserved.
Pass `barrel`, `river` or `puzzle` to run one group.

Shapiro–Boyko's no-repeat Nim and two Logic/Machine Partner variants:

```sh
node tests/emulator/shapiro-boyko-nim-logic.cjs
```

Checks the 98-, 71- and 88-step source listings, card keyboard setups,
provenance and the single truncated printed opcode. Nim is compared with an
independent finite game graph: complete games, both first players, all angle
modes, restarts and two documented failures of the author's strategy. These
failures remain in the original listing; the card does not promise an optimal
opponent for arbitrary parameters. Both Logic variants are checked against
independent per-position and summed feedback rules, including their unusual
treatment of repeated colors, leading zeros, attempt counts and restarts.
Blind players complete games using only their own guesses and returned feedback.
Pass `nim`, `positional` or `summed` to run one group. Tests do not need scans.

Shapiro–Boyko's two Road games, Queen and Reverse Bulls and Cows:

```sh
node tests/emulator/shapiro-boyko-road-queen-bulls.cjs
```

Checks all 284 unchanged source bytes, provenance, the corrected mnemonic at
page 143 address 68 and each card's keyboard setup after dirty registers.
The Road variants use an independent physical-board graph with retrograde
analysis for backward moves and cycles. Covers complete games, first-player
choice, both outcomes, rejected integer moves, the three-error penalty and
documented gaps in the original input checks. Queen uses an independent
legal-move graph and all eight initial columns. Reverse Bulls covers all
99 secrets with proper digit multiplicity, leading zeros, reversal completion,
the actual maximum of 11 questions and keyboard restarts. Printed examples run
in all three angle modes. Pass `road`, `queen` or `bulls` for one group.

Shapiro–Boyko's Tic-tac-toe variants, Digits, Trihex, Hanoi helper and Bridg-it:

```sh
node tests/emulator/shapiro-boyko-board-digits-hanoi.cjs
```

Checks 369 printed code bytes with one declared Hanoi opcode correction,
unchanged MK-61 Bridg-it return instructions, provenance and all six card
setups after unrelated register values. The ordinary and wild Tic-tac-toe
strategies use independent paper-board game trees, including early win
signals and all first moves. Digits uses independent multiset feedback with
repeats and leading zeros. Hanoi uses physical disk stacks and reproduces
the literal printed-code failure. Trihex checks its nine lines, implied
defensive moves, packed replies and XY reads. Bridg-it checks a complete
printed game, relative replies, 80 distinct pairings and 12 games on four sizes.
Geometric edge legality and corner connectivity account for the unpreventable
horizontal boundary extensions that the original program does not output.
Pass `classic`, `wild`, `digits`, `hanoi`, `trihex` or `bridge` for one group.
The source book and OCR files are not needed to run the tests.

Ochkov–Khmelyuk's eight-step Bridg-it and Sistepskiy's Kvant games:

```sh
node tests/emulator/ochkov-kvant-games.cjs
```

Checks the 8-step Bridg-it, 48-step Bashe and 67-step Ballistic Game against
source-code fixtures and the two declared printed-code corrections. Uses each
card's keyboard setup after unrelated register values. Bridg-it checks every
move and three board IDs in all angle modes, complete legal games, the card's
numbered board and all 1,048,576 final pairing assignments against independent
connectivity. Bashe checks 280 positions against integer misere rules, both first
players, complete wins and losses and restarts. Ballistic Game checks both
trajectories against analytical formulas, varied time steps/gravity, coordinate
reads, ground crossing, full restarts and the fractional-step failure of the
literal printed division opcode. Pass `bridge`, `bashe` or `ballistic` to run
one group. No source scans or downloaded books are needed to run these tests.

Romanovskis's turtle, snail and millipede race:

```sh
node tests/emulator/romanovskis-race.cjs
```

Checks the card's keyboard setup, the book's decimal generator against an
independent integer model, reproducible seeded games, continuation across
restarts, all seven winner combinations and recovery from invalid seeds.

TI-59 book adaptations (Hamurabi, Solitaire and Star Trek):

```sh
node tests/emulator/book-adaptations.cjs
```

Loads the delivered listings (103–105 steps) and uses each card's keyboard setup.
Checks rejected input without changing game resources, recovery, a complete
Solitaire solution against an independent board model and rejection of malformed
coordinates before any board writes. Hamurabi's annual events are checked with
an integer oracle, including different plague outcomes for the same harvest,
variable rat losses and three complete ten-year games. Star Trek must produce
all three scan errors and win all four levels using only public scan displays.
Resource checks, empty launchers, shield limits and terminal inspection are
covered too. Pass `solitaire`, `hamurabi` or `trek` to run one group.

Csákány's cards and numbers solitaire:

```sh
node tests/emulator/csakany-cards-numbers.cjs
```

Checks the 105-step listing with the card's keyboard setup and an independent
integer deck/rules model. Covers the 100000-state generator cycle and first-pair
rank bias across all seeds; seven complete ROM games; every physical card and
rounding of its bit mask; early victory and the last stock pair; normalized
negative, fractional and very large seeds; retained products after failed
pairs; all angle modes; ignored numeric input during play and at completion; terminal stops,
restarts and the book's division example. The card explicitly identifies the
no-recycling waste rule as an adaptation choice.

Csákány's either/or card game:

```sh
node tests/emulator/csakany-either-or.cjs
```

Checks the 104-step listing and both mode launches using the card's keyboard
preparation. Complete solo and two-player games are checked against an
independent scoring/rules model; finite-deck changes must account for exactly
one card per move, with no fifth copy. Covers both choices, alternating players,
hidden solo discards, invalid and repeated codes without resource changes,
copy-number boundaries and zero/upper-end RNG proposals in the unchanged ROM
program, all angle modes, thirteen complete games with continued native RNG
state, terminal reports after a return to 00 and full keyboard restarts.
Taking all known digits must
reproduce the card's exact 45-point control game.

Romanovskis's regularity rally:

```sh
node tests/emulator/romanovskis-regularity-rally.cjs
```

Checks the card's keyboard setup, all nine book stages, inclusive time limits,
the strict 60-point failure threshold, cumulative penalties, invalid-speed
correction and restarts in all three angle modes.

Regularity rally with generated routes:

```sh
node tests/emulator/romanovskis-variable-rally.cjs
```

Checks complete nine-stage rallies against an independent decimal generator,
different routes on restart, exact replay from a seed, independence from player
speeds, failure of the old fixed answers, the 50/60-point boundary, invalid-input
recovery and all angle modes. The original fixed book route remains separate.

Romanovskis's soft lunar landing:

```sh
node tests/emulator/romanovskis-soft-landing.cjs
```

Checks keyboard setup and successful landings from all three book scenarios
against an independent quadratic-root model. Contact must stop the last interval
before post-impact braking, including a trajectory that would dip below the
surface and then rise within a second. Fuel and elapsed time use the shortened
interval. Also covers speed boundaries, empty tanks, ascent, invalid-input
correction, terminal displays and a new flight in all three angle modes.

Pustyshka / hidden-memory experiments:

```sh
node tests/emulator/probe-pustyshka.cjs
node tests/emulator/trace-pustyshka.cjs --corruption
```

The first script reproduces keyboard protocols and their failure cases. The
second traces the ROM marker search and verifies the cause by intercepting one
ALU input in an explicitly labelled counterfactual copy. Neither changes the
emulator core. See [the mechanism analysis](../../docs/23-pustyshka-hidden-memory-experiment.md).

Continuous program-mode write/read protocols:

```sh
node tests/emulator/probe-pustyshka-program.cjs
```

This verifies one full decimal value or three integers in 0..999, including
repeated reads, erased ordinary registers, stack cleanup, nested calls, raw
numeric words, and all 105 program bytes. The exact programs are stored in
`fixtures/pustyshka-{triple,scalar,demo}.hex`; the demo generates its own inputs.
`probe-pustyshka-program.cpp` runs broader cases on the unchanged native emulator
using the same fixtures and its public API. Commands, placement constraints,
and build instructions are in [the program protocol](../../docs/24-pustyshka-program-protocol.md).

Hidden-memory capacity observations:

```sh
node tests/emulator/probe-pustyshka-capacity.cjs
```

This checks four independently written full words, their separation from all
105 program bytes, a limited four-value recovery example, and counterexamples
to its general use. A separate, explicitly host-injected eight-word experiment
tests retention only; it does not establish an eight-value calculator protocol.
See [the capacity analysis](../../docs/25-pustyshka-capacity.md).

Stock-ROM use of the M2 lane and Ms reserve:

```sh
node tests/emulator/probe-ms-usage.cjs
```

This traces all three processors, checks 126 opcode/input combinations against
a control machine, and observes the communication-channel handshake. Explicit
host injections distinguish the emulator's zero-filled reset from ROM startup
and verify retention of all 56 Ms bytes. It also checks repeated reads without
a calculator write and the footprint of the existing hidden-memory writer.
See [the purpose and startup analysis](../../docs/26-ms-memory-purpose.md).

Reserved K1/K2 commands and surviving M2 transfer primitives:

```sh
node tests/emulator/probe-ms-rom.cjs
```

This checks keyboard encoding as 55/56, compares direct and programmed
execution with NOP, and traces the shared completion path without Ms writes.
It also matches internal ROM fields with the book and exercises the stock
C7, C8, and BB → BC transfers using explicitly host-selected internal
instruction addresses and scratch data. These isolated executions are not
keyboard access protocols. Compositions with D6, DD → D4, and C9 additionally
check bidirectional numeric-word and full-page exchanges, preservation of the
two extra tetras in numeric mode, and restoration by a second exchange. Page
selection is supplied by the host; the outer loop is not recovered or tested.
Details are in [the Ms analysis](../../docs/26-ms-memory-purpose.md).

Original programs from newly checked web sources:

```sh
node tests/emulator/web-source-games.cjs
```

Checks 27 source listings and their card keyboard setups, two new games, the
67-step Eight Queens helper, repaired physical-page imports and four removed
duplicates. Independent models cover complete Bashe and number-guessing games,
the island's eight-year budget, board visibility, arithmetic exercises, memory
answers, landing dynamics, ballistic shots and nonattacking queens. Also covers
parity interfaces, Kaufsten trade and events, flight controls and pause, the
MK-54/MK-61 opcode incompatibility and documented original calendar errors.
The original MK-54 programs are exercised in basic mode; they are not presented
as MK-61 adaptations. Pass any of `new`, `island`, `parity`, `arithmetic`,
`memory`, `fox`, `landing`, `tank`, `kaufsten`, `calendar`, `compatibility`,
`flight`, `queens` to select groups. The full Queens search takes about a minute
on the development machine. No downloads are needed; provenance and limitations
are recorded in the [website audit](../../docs/33-web-game-sources-audit.md).
