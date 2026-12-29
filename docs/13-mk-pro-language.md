# MK-Pro Language

MK-Pro describes a compact calculator program in human terms: state, reads,
display output, loops, and functions. It does not ask the author to enable
dark entries, X2 tricks, overlays, or undocumented opcodes. Those are MK-61
machine capabilities, and the optimizer may use them whenever
its effect checks and local static proofs allow the rewrite.

The runnable examples in top-level `examples/*.mkpro` are intentionally written
in this V2 human DSL. MK-Pro source is one `program` block, plus optional report
metadata; standalone raw calculator listing syntax is not part of the language.

## Shape

```mkpro
program CounterGame {
  state {
    score: counter 0..9 = 0
    food: counter 0..9 = 5
  }

  fn main_screen() {
    pause(score, food)
  }

  fn game_over() {
    halt(0)
  }

  loop {
    main_screen()
    key = read()

    match key {
      2 => gain()
      8 => spend()
      otherwise => game_over()
    }
  }

  fn gain() {
    score++
    main_screen()
  }

  fn spend() {
    food--
    main_screen()
  }
}
```

## No Hints

MK-Pro has no bracket hint syntax. If a word does not change the lowered program,
validation, or optimizer choices, it belongs in a comment, not in the language.
The compiler owns implementation choices such as X2, dark entries, overlays,
register placement, display bytes, and undocumented opcodes.

The modern parser surface uses only the current command shapes:
`pause(...)`, `preview(...)`, `halt(...)`, `name = read()`,
`if`, `unless`, `match`, `for`, `while`, `loop`, `break`, `continue`, `raw`,
and `fn` blocks. Old command-shaped
source such as `read X`, `pause X`, `stop X`, `move X <dir>`, `screen ...`,
`turn ...`, `rule ...`, `challenge ...`, `fleet ...`, `encounters ...`, or
`world ...` is not a separate parser surface; it fails as ordinary invalid
syntax instead of being kept as legacy keywords.

## Comments

MK-Pro accepts line and trailing comments with either `//` or `#`:

```mkpro
// A whole-line comment.
key = read()  # A trailing comment.
```

## Top Level

Only optional report metadata and machine-profile directives belong outside
`program`:

- `reference name`
- `feature mk61`
- `feature mk61s-mini-expand`

Game meaning belongs inside `program`. Counters, cell sets, maps, events,
random, or packed-table facts should become ordinary declarations, `state`,
loops, matches, and functions. The compiler report shows which
registers, overlays, setup
constants, hex mantissas, random initialization, or other implementation tactics
were selected.

## Program Blocks

The current human DSL surface inside `program` is:

- `state { ... }` for game state, counters, masks, coordinates, and
  scratch fields.
- `board name(0..9, 0..9)` for fixed-board coordinate domains.
- `board name(encoding)` for compact generated coordinate domains.
- `loop { ... }` for the main game loop and `fn name(...) { ... }` for named
  actions.
- `name = read()` inside a loop or function for a player-entered value.

Functions should stay at the level of game actions: `player = player + 10`,
`safe_landing()`, normal assignments, comparisons, dispatch, and halts. The
lowerer turns those into assignments, display commands, dispatch, and stops.

Variables come from `state { ... }` fields, board/domain bindings, and function
parameters. Assigning to an undeclared name still works — the compiler
allocates a register implicitly — but emits a warning, because on a machine
with 15 registers a typo silently eats one. `name = read()` targets are
promoted to scratch state fields without a warning. The `--strict` CLI flag
(`strictAllocation` in the API) turns every implicit allocation into an error,
including the silent `read()` promotion. This includes reads. If you declare
only `score`, then `halt(socre)` reports the source line and suggests `score`
in strict mode. The compiler omits the suggestion if several names are equally close.
The same rule applies to names starting with two underscores. For example,
`halt(__score)` requires a declaration of `__score`. Internal register names
in a listing do not declare variables in the source.

Strict mode checks function names and argument counts before removing
unreachable branches. Both `if 0 { halt(typo(1)) }` and
`if 0 { halt(abs(1, 2)) }` report errors on the line of the call.

Strict checks also cover state initializers and individual bank elements.
Given `a: packed[1..2]` and `fn zero() { return 0 }`, the index in `a[zero()]`
is out of range. Constant `match` labels `0` and `(-1) ^ 2 - 1` are duplicates.
A known value still has its effects. Even in the presence of
`fn random(t) { return 7 }`, `random(3..3)` draws once and returns 3.

A field can have the spelling of a keyword. Both `board=7` and `board = 7`
assign 7 to an existing field. This also applies to `const` and `fn`. In
`fn f(a) { return a }` the parameter is local even if a bank is named `a`
and `f` has no callers. The function name `read` is reserved.

Field names must be unique across all `state` blocks in a program. Duplicate
boards, functions and repeated parameters in one signature are errors.
Different functions may use the same parameter name.

State may declare `expected_mode("rad"|"deg"|"grd")` to emit a setup-time
angle-mode check. Use `expected_mode_only(...)` when the source also promises
that the Р-ГРД-Г switch will not change while the program is running. That
stronger form enables runtime trigonometric rewrites whose result depends on
the selected angle units.

### Display formats

`pause`, `preview` and `halt` accept the same list of fields. A field can be
a variable, an expression or a display string. `pause` waits for `С/П`,
`preview` continues execution and `halt` ends the program.

```mkpro
state {
  bottles: counter 0..99 = stack.X
}

fn beer() {
  pause("BEEr ", bottles:02)
}
```

Commas separate fragments without adding characters. Write
`pause(a, " ", b)` for a space or `pause(a, "-", b)` for a dash.
Every fragment needs a comma before the next one.

A width of 1 through 8 may follow an expression. Use `:3` to pad on the left
with spaces and `:03` to pad with zeroes. Spaces at the edges are invisible.
The examples use `a = 1` and `b = 2`, with `b` declared as `counter 0..99`.
The table omits the decimal comma that the MK-61 shows after an integer.

| Statement | Display |
|---|---|
| `pause(b:3)` | `2` |
| `pause(b:03)` | `002` |
| `pause(a, b:3)` | `1  2` |
| `pause(a, b:03)` | `1002` |
| `halt(a, b + 0)` | `102` |
| `pause(a, "-", b + 0:02)` | `1-02` |
| `preview(a, ".", b:02)` | `1,02` |
| `halt("002")` | `002` |

In a list, a counter's default width comes from its range. The compiler
also uses constants and simple integer arithmetic to infer widths. When
`b = 20`, the lists `a, b`, `a, (b)` and `a, b + 0` all display `120`.
An unknown field in a packed number defaults to one digit. Specify an
explicit width for a multi-digit `packed` value. A single expression without
a width uses the calculator's ordinary numeric display.

Array elements and simple function results retain their inferred widths.
With `b: counter 0..9 = 9` and `fn inc(t) { return t + 1 }`,
`halt(1, inc(inc(b)))` displays `111`. The two calls give a range of
2 through 11, which takes two places. The expression `b + b - b` fits
in one place. With `c: counter 0..99 = 2`, `halt(1, ".", c + 0)` displays
`1,02` because the range reserves two places after the point.

Each occurrence of a field contributes to the display. With
`n: counter 0..8 = 1`, `halt(n + 1, n + 1)` shows `22` and
`halt(n + 1, (n + 1):02)` shows `202`.

For `n: counter -9..9`, `digit_add(n, 2, 1)` equals `n + 10` and
ranges from 1 to 19. Thus `halt(1, digit_add(n, 2, 1))` displays
`103` for −7 and `119` for 9. With `c: counter 0..99`, both
`2 * c - c` and `sum(c, c, -c)` take the same two places as `c`.
With `fn sub(u, v) { return u - v }`, `sub(c, c)` always yields zero
and takes one place. These bounds rely on exact intermediate arithmetic
and repeated reads of the same value.

With `x: counter 0..99`, `x * 0.5 * 2` takes two places. Enter 23
and `halt(1, x * 0.5 * 2)` displays `123`. For
`v: counter[1..2] 0..99 = [23, 2]`, `halt(1, 2 * v[1] - v[1])` also
shows `123`. Both references read the same slot. A subscript containing
`read()` requests a fresh value on each access.

With the same declarations, `halt(1, x / 2 + x / 2)` and
`halt(1, sum(v[1], v[1], -v[1]))` also show `123`. The range of the
whole field determines its width. For odd `x` each half has a fractional
part, yet their sum is an integer that fits in two places.

For `x: counter 0..256` both `x / 2 + x / 2` and
`sum(x / 2, x / 2)` take three digits. With `x = 23`,
`halt(1, sum(x / 2, x / 2))` displays `1023`. The compiler checks
that the intermediate results fit the eight-digit mantissa exactly.

For `packed` fields `a = 1` and `b = 2`, `halt(a, ".", b)` and
`halt(a + 0, ".", b)` display `1,2`. Repeating `a` displays `1,1`.
A bitwise row such as `bit_not(5 / 9)` after the point uses its video
digits. The `packed` declaration alone does not select that format.
Both `halt("L.0")` and `halt("L", ".", "0")` display `L,0` because
the zero is part of the text.

For a function with a single `return`, the compiler can infer the width from
the arguments at the call site. With `x: counter 0..99` and
`fn next(t) { return t + 1 }`, the range of `next(x)` is `1..100`.
The second field takes three digits. For input 42, both `halt(1, next(x))`
and `halt(1, x + 1)` display `1043`.

With `i: counter 0..9`, `digit_add(i, 2, 7)` ranges from 70 to 79 and
`grid_norm(i, 10)` ranges from 1 to 10. Each field takes two digits.
At `i = 5`, `halt(1, digit_add(i, 2, 7))` displays `175`. At `i = 0`,
`halt(1, grid_norm(i, 10))` displays `110`.

For a compact integer display, leave the first field unpadded. At 9:05
`pause(hour, minute:02)` shows `905` and `pause(hour:02, minute:02)` shows
`0905`. The latter needs an extra register. Embedded spaces require display
masks and may cost more than zeroes.

Each numeric field must hold an unsigned integer that fits its width.
The compiler rejects a declared range that exceeds the width, such as
`b:01` for `0..99`. There are no runtime range checks. Ordinary displays
have eight positions. A decimal point takes no position. A fractional field
with an explicit width retains trailing zeroes (`1,20`) and needs one
spare position after the fraction.

A composed display accepts one decimal point or comma across all fields.
A leading point supplies a zero. Both `halt(".5")` and `halt(".", 5)` show
`0,5`. Internal spaces occupy cells even next to a point. Both
`halt("1 2.3")` and `halt(1, " ", 2, ".", 3)` show `1 2,3`. The parser
rejects `"1.2.3"`.

The MK-61 cannot reliably preserve an initial zero on a screen with letters,
separators, embedded spaces or fixed fractional digits. For example, replace
`pause(a:02, "-", b:02)` with `pause("L", a:02, "-", b:02)` for `L01-02`
or `pause(a, "-", b:02)` for `1-02`. When the first field of a compact
number is zero, leading blanks disappear and fractions may lose trailing zeroes.

`pause`, `preview` and `halt` evaluate fields from left to right. With `a = 1` and
`b = 2`, `halt(a, b:02)` displays `102` even when both fields are
`packed`. If `inc()` increments `a` and returns the new value,
`halt(a, inc())` displays `12`. The first field retains the value of
`a` from before the call.

Text fragments in `pause(...)` use the MK-61 display alphabet: digits, spaces,
`-`, `L`, `С`, `Г`, and `Е` (Latin `C`, `D`/`G`, `E`, `O`, and Cyrillic
lookalikes are normalized where they map to calculator cells). Strings are
display-only; they are not runtime string values. A temporary assignment such
as `clue = "-"` is only propagated into a following `pause(...)` when the
compiler can prove the value is used as a display fragment. This lets code write
patterns such as:

```mkpro
clue = "-"
pause(room, " ", clue)
```

and still lower it as the display template `pause(room, " -")`, without storing
`"-"` in a numeric register.

Quoted `"1E2"` and `"1Е2"` both display the three glyphs `1Е2`. Unquoted
`1E2` is the number 100. Both `O` and `О` become zero before format checks.
`"O1"` preserves both digits. Edge spaces in `" 1 "` are invisible.
The compiler reports `display-width` for `"O 1"`, `"-01"` and `"-0 1"`
because those forms cannot preserve the leading zero. `"-12"` is valid.

The lowering keeps short special cases first (`ЕГГОГ`, prebuilt literal video
strings, sign/exponent tricks, and other known compact forms). If no special
case applies, a generic display-cell builder handles fixed-width mixed screens
up to eight display cells, including combinations of numeric fields and literal
cells such as `pause(room, " ", arrows, " ", clue)`, `pause("L-L ", clue)`, and
`pause("L0 ", clue)`. Leading and trailing literal spaces are trimmed because the
calculator display has no stable visible edge space.

A packed video row can also be spliced under a one-digit leading field with
`pause(floor, ".", row)` when `row` is a `packed` value that already contains the
seven fractional display cells. This matches source listings that build a room
picture first and then insert the current floor with `↔; F↻; ВП`.

`pause(...)` displays a value and waits for the player to press `С/П`.
Execution then resumes. If the next statement reads input, the compiler can
combine both actions into a single stop.

```mkpro
pause(score:03)
move_number = read()
```

Each `read()` that executes requests one number. Inputs are evaluated
from left to right. In `halt(read() - read())`, entering `3` then `2`
gives `1` even if you press `Сх` before typing the second number.
With `a = 5`, entering `3` for `a += read()` gives `8`. In
`read() && read()`, a first input of zero skips the second prompt.

`pause(x)` displays the current value of `x`. If `x` starts at zero
and you assign `x = 7`, the sequence `pause(x)` followed by `halt(0)`
shows `7` first and `0` after you press `С/П`.
Two numeric displays still give two stops when the values agree.
For example, `pause(2 + 2)` followed by `halt(4)` shows 4 twice.
Use `halt(4)` alone for a single final screen.

You can compare keyboard input directly. The condition in
`if read() > 3 { halt(1) }` reads one answer. The condition in
`if read() < read() { halt(1) }` reads two, from left to right.

A function that ends in `pause` supplies the stop for a following `read()`.
Enter `3` and `7` in this example. The calculator shows `42` twice, then `37`.
Press `С/П` once for each reply. A function ending in an `if` must pause on
both paths. A `preview` keeps running and cannot supply an input stop.

The same stop works for `if read() > 2` and `halt(!read())`. If `ask()`
shows `42`, enter `3` and press `С/П` once to see `0` from `halt(!read())`
immediately after the call. A read on the right of `&&` or `||` still
runs only when the left operand requires it.

An unconditional read in a later argument can use the same stop.
With `x = 0`, enter 3 at `pause(7)`. The next statement
`halt(sum(!x, read()))` immediately shows 4. With
`fn pair(u, v) { return 10 * u + v }`, `halt(pair(!x, read()))`
shows 13 for the same answer.

A `return` after `pause` closes the function's prompt. If `showval(t)`
executes `pause(t)` followed by `return t`, `showval(3) + read()`
first shows 3. Press `С/П` and enter 5 at the next stop to get 8.
A function that ends in `return read()` takes its own input at its pause.

A function can also take its first input at the caller's pause. With
`fn f() { return read() + 1 }`, put `halt(f())` immediately after `pause(42)`.
Enter `3` at the `42` prompt and press `С/П` once to see `4`.

The same rule applies to repeated calls. If `f()` returns `!read()`,
entering `3` at the caller's `pause(42)` gives `0` in one step.
A call without a preceding pause still requests input. When a function
ends in `match`, a following read can use the last prompt if every arm,
including `otherwise`, ends in a pause.

This also works directly after an `if` with an `else` or an exhaustive
`match`. When every branch ends in `pause`, enter the answer at that
prompt. If any path skips the pause, the following `read()` issues its
own stop.

The rule applies to the source even when the branch is constant. With
`x: packed = 1`, `if x { pause(8) }` lacks an `else`. Press `С/П` without
typing at 8, then answer the separate stop for `halt(read())`. With a
prompt on both arms, even `y = int(read())` accepts the answer immediately.

The same rule applies to a `read()` inside `fn ask() { return read() }`.
An assignment between `pause(7)` and `halt(ask())` separates display and
input even for `x = x` or a result that is never used again.

With `fn plus(t) { return ask() + t }`, type 3 at `pause(7)`.
The following `halt(plus(2))` displays 5. An intervening assignment
requires a separate stop for the answer, even through nested calls.

With `x = 0` and `fn id(t) { return t }`, enter 3 at `pause(7)`.
Both `halt(id(!x) + read())` and `halt((x || 1) + read())` go straight
to 4. A read inside the right operand of `||` or `&&` asks for input
only when that operand runs.

Pure calculations in a formula preserve an answer to a mandatory input
immediately following a pause. With `x = 2`, entering `3` at `pause(7)`
gives `3` for `halt(!x + read())`. With `fn inc(u) { return u + 1 }`
and `fn f(p) { return read() + inc(p) }`, `halt(f(2))` gives `6`.
In `--strict` mode the compiler checks names and arity even inside
arguments passed to unused parameters.

With `x = 2`, enter `3` at `pause(7)`. Both `halt(x ^ 2 + read())` and
`halt(x * x + read())` go straight to `7`. With
`fn ask(p) { return read() + p }`, `halt(ask(2))` gives `5` at the same
prompt. A second `x = read()` requests a new answer even if the first
value only selected a branch.

When a function reads into a state field `x` and executes `return x`,
the answer remains in `x` after the call. Display arguments take their
values from left to right. Suppose `i = 2` and `inc()` increments `i`
and returns its new value. Enter 5 at `pause(7)`. The next statement
`pause(i, read(), inc())` displays `253`. A final `halt(i)` displays `3`.

Enter `1E-50` at `x = read()`. The minus in `halt(-max(x, 0))` changes
the sign of the value even when the keyboard was in exponent mode.
The result is `-1E-50`.

If `ask(t)` starts with `y = read()` and returns `y + t`,
`halt(ask(1))` immediately after `pause(7)` adds one to the answer.
Enter 3 to get 4. Insert `y = 5` between the pause and the call and
the function requests another input, even though it overwrites the 5.

Change the first line of the function to `y = read() + 1`. Enter 3 at
`pause(7)` to get 5 immediately from `halt(ask(1))`. This also works for
`ask(id(1))` with `fn id(t) { return t }`. The first label in `read(), 3`
of a `match x + 0` can take the same answer. The second label is tested
only if the first misses.

Writing `y = 1 + read()` also uses the answer at the pause. The same
holds for the first label `read() + 1`. With `x = 2`, entering 1 selects
this arm. If a label calls a function that stores an answer in `x`,
the comparison still uses the value of `x` on entry to `match`.

Suppose `inc()` increments `y` from 2 to 3 and returns 3. Consider
`pause(7)` followed by `halt((x && inc()) + read())`. When `x = 0`,
enter 3 at the pause. The call is skipped and the result is 3. When
`x = 1`, press `С/П` at 7 and enter 3 at the next stop. The call has
updated `y`, the logical result is 1 and the final result is 4.

The sign in `-entered()` also applies to the whole number. Enter
`1E-8` at `pause(7)` to see `-1E-8` at `halt(-entered())`.

An input stays in its variable until the next write. With `x = read()`
and input 7, `pause(!x)` displays 0 and a subsequent `halt(x)` displays 7.
Replace the pause with `if x > 0 { x += 2 }` and the result is 9. Testing
the value or displaying another number inside a branch leaves `x` intact.

```mkpro
program Ask {
  state {
    a: packed
    b: packed
  }
  fn ask() { pause(42) }
  ask()
  a = read()
  ask()
  b = read()
  halt(a * 10 + b)
}
```

Use `halt(...)` for the final screen. To update the display while the program
keeps running, use `preview(...)`.

`pause("ЕГГОГ")` lowers as a resumable error pause: the compiler emits the
one-cell error opcode plus a skipped padding cell because the calculator resumes
at the cell after that padding. `halt("ЕГГОГ")` can use only the one-cell error
opcode because the source-level terminal path has no resumable continuation.

`preview(score:03)` and `preview("L", score:03)` display fields without
emitting `С/П`. The next calculation may overwrite the displayed value.
`preview("ЕГГОГ")` is invalid because the error instruction always stops
the calculator. Use `preview(frame(...))` for animation. An `at` call is
valid only as an overlay directly inside `frame`, including in strict mode.

Do not write setup or storage tactics as top-level implementation blocks:

```mkpro
preload R9 = 0.5
table packed code_overlay giant_country_tables { floor_plans may_overlay address_cells }
```

MK-Pro keeps real game facts in the game language:

```mkpro
strength: counter 0..99 = 40

plans: cells(giant_country) = random()
```

## Compile-Time Constants

Declare fixed numeric values that never change at runtime with `const` at program
scope (alongside `state`, boards, and functions):

```mkpro
program RamboIII {
  const REINFORCEMENT_CAP = 10000
  const VICTORY = 8.1020088E14

  state {
    scratch: packed
  }

  fn won() {
    halt(VICTORY)
  }

  fn reinforce() {
    scratch = int(random_state * REINFORCEMENT_CAP)
  }
}
```

Rules:

- The right-hand side must be a **compile-time numeric expression**: literals,
  references to earlier `const` names in the same program, `+ - * / % ^ **`,
  unary `-`, and comparisons. Calls such as `random()`, reads, and state names
  are rejected.
- `const` names cannot be assigned; they are expanded inline wherever they are
  used.
- A `const` cannot reuse a `state` field name.

An integer constant can supply either endpoint of a range in `board`,
`counter`, an indexed bank, `group`, `random`, or a `match` case. It can
also specify a `coord_list` count or a `for` step. A sign can precede
the name, as in `-LIMIT..LIMIT`. To compute a bound, give the expression
its own name.

For a bound or step, the compiler must be able to establish the integer
value after MK-61 rounding. With `const K = 1 + 1E12 - 1E12`, the addition
loses the unit, so `K` is zero. Then `bank[K]` reads element `0`, `0..K`
contains only zero, and `step K` is rejected as a zero step. In an ordinary
formula the calculator can evaluate a constant whose exact value the
compiler cannot establish.

```mkpro
const SIDE = 10
const LAST = SIDE - 1
board ocean(0..LAST, 0..LAST)
state {
  row: counter 0..LAST = 0
  ships: packed[0..LAST] = 0
}
```

The compiler inlines each `const` at its use sites before register allocation and
constant folding, so the name never occupies a state register. The existing
`preloaded-constant` pass still decides whether a repeated literal is cheaper
as an inline digit sequence or a shared preloaded register. Use `const` for named
scalars in expressions (`halt(...)`, `int(x * CAP)`, conditions). Use an indexed
initializer list (see below) when the value is the **initial content of a state
bank cell** at setup time.

Index, range, display width and `match` checks use known values before
instruction selection. For example, `packed_score(0, 1, 0)` gives `0`,
outside a bank indexed by `1..2`. The field in `halt(1, 12 + sin(0):1)`
needs two digits. Using `:02` gives `112`. The labels `0`, `0 ^ 2`,
`sqrt(0)` and `ln(1)` coincide. Only one can appear in the same `match`.

## State Configuration

The `precision 94` directive at the start of `program` requests significant
digits for the computation, not a display width. Extended precision currently
supports the [descending recurrence](../examples/e-94-digits.mkpro)
`x = 1 + x / n` down to `n = 1`. The result occupies R0..RE. Unsupported
requests are errors rather than an implicit fallback to eight digits.
Assigning `digits = 94` only assigns a variable.

State fields carry only data that affects the program:

```mkpro
state {
  strength: counter 0..99 = 40
  score: counter 0..99 = 0

  plans: cells(giant_country) = random()
}
```

Use `counter` for bounded integers, including consumables, scores, fuel,
and remaining-piece counts. Use `coord(domain)` for a cell coordinate,
`cells(domain)` for generated map, mine, wall, or encounter masks, and
`coord_list(domain, count)` for a fixed-size list of coordinates on a board.
The complete canonical state set is `flag`, `counter`, `coord(domain)`,
`cells(domain)`, `coord_list(domain, count)`, and `packed`. Register placement,
address storage, and compact packing are compiler decisions.

Both `counter` bounds are inclusive. A `flag` holds either `0` or `1`.
The compiler checks constant initializers and direct `=` assignments,
including array elements and group fields. For example, with
`lives: counter 0..3`, both `lives = 4` and `lives = 3 / 2` are errors.
The same check applies to computed constants. For example, `sqrt(4)` is
`2`, which is valid for `lives` but invalid for a `flag`. The compiler
rejects a constant when it cannot establish an integer within the range.
Your program is responsible for values from `read()`, the stack, and
runtime arithmetic. The compiler emits no extra checks for them. If a
counter resets to zero, include zero in its range as in
[Game 100 Pig](../examples/game-100-pig.mkpro).

With `x: counter 1..5`, every valid input makes `!x` zero immediately
after `x = read()`. The compiler can omit `r += !x` while keeping the
input stop. After `x--`, the original bound no longer applies. If the
game allows zero at that point, include it in the declared range.

For `x: flag`, the assignment `x = k` fails if `k: packed = 2` stays
unchanged. It also fails for `k: counter 2..3` because every value
in that range lies outside the domain of a flag.

When a field holds a keyboard command for `match`, the compiler can
use the declared integer range of that command. For example, enter
integers from −10 through 10 for `key: counter -10..10` in
[Cave Treasure](../examples/cave-treasure.mkpro). For unrestricted
input, use `packed`.

The same checks apply to computed indices and `match` labels. For
`a: packed[0..1]`, the compiler rejects `a[sum(1, -2)] = 8` because
the index is `-1`. Each of `sum(1, 1)`, `grid_norm(2)` and
`digit_at(42, 1)` is `2`. Any pair in the same `match` produces a
duplicate label, including when a `const` names one of the expressions.

`acos(1)` is zero in every angular mode, so `a[acos(1)]` is out of
bounds for `a: packed[1..2]`. Duplicate label checks include expanded
formulas. For example, `packed_score(0, 1, 0)` and `0` denote the same label.

The checks also follow simple functions with a single return. Given
`fn id(t) { return t }`, the compiler rejects assigning `id(2)` to a
`flag`, calling `bit_mask(id(28))` or `digit_at(42, id(1.5))`, and
using both `0` and `id(0)` in one match. This analysis preserves argument
evaluation in the executable program.

The range belongs to the declared variable. With `a: flag = 1` and
`x: packed`, the assignment `x = a + 0.5` stores `1.5` in `x`.
The test `if x == 1` is false. This also holds for `a: counter 0..1 = 1`.

Use `packed` for ordinary numeric storage that is not a bounded counter: reserves,
random seeds, scratch fields, terminal video values, and other calculator-shaped
numbers that may include decimals or large magnitudes. A `counter` carries a visible
digit range; `packed` does not.

```mkpro
state {
  reserve: packed = 25000
  random_state: packed = 0.5
  scratch: packed = 0
}
```

Some original MK-61 games store several related facts in one register as a single
decimal value, such as `5000.999` for strength and distance together. Express that
as one `packed` field with the same literal; the compiler stores the value, not a
separate game model.

### Initializer dependencies

Argument checks also apply after substitution. With `k: packed = 2`
in an earlier field, `bit_mask(k + 26)` uses bit 28 and
`digit_at(73, k - 0.5)` uses a fractional position. Both initializers
are compile-time errors.

An initializer can read the starting value of an earlier scalar field.
This program displays `1235`, then `5`.

```mkpro
program Startup {
  state {
    x: packed = 1234
    y: packed = x + 1
    last: packed = digit_at(y, 1)
  }
  x = 0
  pause(y)
  halt(last)
}
```

The compiler substitutes known values at compile time. Replace `1234`
with `random(1000..1999)` and the installer draws once, computes `y`
and extracts its last digit. Later writes to `x` leave `y` and `last`
unchanged. You can also start with `x: packed = stack.X`. Referring to
the field itself, a later field or a field without an initializer is an error.

Setup evaluates random draws in declaration order and list elements from
left to right. If `a: packed[1..2] = [random(1..9), 0]` precedes
`b: packed = random(1..9)`, the first draw goes to `a[1]` and the second
to `b`, regardless of register allocation.

List elements accept the same formulas as scalar initializers. The second
element of `[1, random(3..3) > 0, 2]` receives `1` after one draw.
Given `x: packed = random(3..3)`, the installer evaluates `1 + (!x)` to `1`
and `1 + 2 * (3 + int(x))` to `13`. With `n = 234`, `i = 2` and `p = 7`,
the expression `9 - digit_add(n, i, p)` gives `-295`.

You can read an initialized element of an earlier array or group at a
constant index. The index can be a constant expression, as in
`tickets[1 + 1]`. Put reads with runtime indices in the program body.

```mkpro
program Ticket {
  state {
    tickets: packed[1..3] = [12, random(23..23), 45]
    saved: packed = tickets[2]
    digit: packed = digit_at(random(67..67), 1)
  }
  tickets[2] = 0
  pause(saved)
  halt(digit)
}
```

The screens show `23` and `7`. The installer draws twice. Reading
`tickets[2]` reuses the value stored in the slot. In `digit_at`, `digit_set`, `eq_any`
and `near_any`, the installer evaluates each argument once, left to right,
even if the formula uses the value several times.

### Indexed State Banks

When several parallel arrays share the same index range, declare them as a state
group:

```mkpro
state {
  front_line: group(1..3) {
    front: packed = 5000.999
    robots: packed = 0
  }
}
```

Read and write group members with indexed access:

```mkpro
front = front_line[slot].front
robots = front_line[slot].robots
front_line[slot].front += scratch
front_line[2].robots = 0
```

The group range is inclusive. All members in one group must use the same range.
Nested groups are not supported, and a group member cannot also declare its own
`[min..max]` index range.

An array or group index must be an integer within its declared range.
For `slots: packed[1..3]`, `slots[1.0]`, `slots[sqrt(4)]` and `slots[1 + 2]` are valid.
Reading `slots[3 / 2]` or writing `slots[0.9] = 8` is a compile-time error.
The index `1 / 3` is invalid even for a range starting at zero.
This check includes expressions with `const`. For a variable index, the
program must ensure the value is integral and in bounds. The compiler
adds no run-time checks.

If the entire possible index range lies outside the array, compilation
fails. For `a: packed[0..1]`, `a[k] = 9` is invalid with a
`k: counter 2..4`. With `k: packed = 2`, the value at the access matters.
Putting `k = 1` before the write makes the index valid. Putting it after
the write leaves the error in place. Likewise, assigning `x = k` to a
`flag` fails if `k` is known to be 2 at that point.

If one branch sets `k = 2` and the other sets `k = 3`, both paths lead
outside `a[0..1]`. Change the second assignment to `k = 1` and the
index may be valid. The program must then choose a valid path.

The destination address is evaluated before the right side. In
`a[k] = fix()`, the call is too late to correct an invalid index.
In `a[i] = a[1 - i]`, reading a different slot preserves the original
destination. If a function changes `i` between two reads, the second
read uses its new value. See [two addresses in one array](../examples/README.md#two-addresses-in-one-array).

With `a: packed[1..2] = [3, 5]`, `i: counter 1..2` and `x: counter 1..5`,
the update `a[i] += 5 * x` puts a value between 8 and 30 in the selected
slot. For `y: counter 1..5` this makes `min(max(i, a[i]), y)` equal to
`y`. Changing the index invalidates this bound for the next read.

A skipped call in `0 && fix()` or `1 || fix()` leaves `k` untouched.
The same applies to a skipped constant `match` arm or the body of
`for i in 2..1`. A write inside `fix()` matters only if the call can run.

For example, `match 1` skips `2..4 => fix()`. A label `1..3` always
matches, so a call to `fix()` in `otherwise` is skipped. In both cases
the compiler can keep the known value of `k` if no executed statement
changes it.

The destination index is evaluated before the write. With
`a: packed[0..1] = [1, 2]`, the assignment `a[a[1]] = 9` fails because
the inner access supplies 2 and the last valid index is 1.

An unchanged slot also supplies a known index. With
`v: packed[1..2] = [2, 3]`, writing `a[v[1]] = 9` to `a: packed[0..1]`
fails at compile time. Even after `v[2] = 1` the index `v[1]` is still 2,
so both reading and writing `a[v[1]]` fail. A write to `v[i]` with an
unknown `i` can affect either slot.

Assignments inside an uncalled function or a skipped `if 0` branch
leave `k` unchanged. The check rejects `bit_mask(k + 26)` when
`k` stays at 2. After an update the current value matters. For example,
`i: counter 0..1 = 1` followed by `i++` gives a valid index 2 for
`a: packed[2..3]`.

`slots[1]` and a separately declared `slots_1` store independent values.
The same applies to `front_line[2].robots` and `front_line_robots_2`.
Always supply the index when reading or writing an array or group.
`slots = 9`, `halt(slots)` and `front_line++` are errors in both modes.
Use `slots[1] = 9`, `halt(slots[1])` or `front_line[2].robots++`.

In `slots[next()] = n != 0`, the program calls `next()` once before testing
the current value of `n`. If the right side changes the index, the result
still goes to the originally selected slot.

A compound assignment reads the old value before evaluating the right side.
Suppose `n = 2` and `tick()` increments and returns `n`. Both `n += tick()`
and `n = n + tick()` give `2 + 3 = 5`. The same rule applies to `-=`, `*=`,
`/=`, `%=`, `^=` and `**=`.

Keep the right side grouped when expanding `+=`. For example,
`a += a - (2 == a)` means `a = a + (a - (2 == a))`. With `a = 2` the
comparison yields `1`, so the new value is `2 + (2 - 1) = 3`.

A single number initializes every element of an array or group field.
For example, `slots: packed[1..3] = 0` is equivalent to
`slots: packed[1..3] = [0, 0, 0]`. Writing to `slots[i]` leaves the other
elements unchanged. If the program starts by assigning numbers to individual
elements, the compiler can load those numbers into the registers during setup.
This works with a list of numbers too. Both initializers above give `7` in
two main program instructions below. The registers already contain `0`, `7`
and `3` when the program starts.

```mkpro
program Slots {
  state {
    slots: packed[1..3] = [0, 0, 0]
    i: packed = 2
  }
  slots[2] = 7
  slots[3] = 3
  halt(slots[i])
}
```

With `slots[1] = 3`, `slots[2] = 4`, and `i = 2`, both `10 + slots[i]`
and `slots[i] + 10` give `14`. When a function supplies the index, both
`slots[index()] = 5` and `slots[index()]++` call it exactly once.

Start with `slots = [4, 5, 6]` and `i = 1`. After `slots[i] += slots[i+1]`
the array holds `[9, 5, 6]`. Starting again and running
`slots[i+1] = slots[i+1] - slots[abs(i)]` gives `[4, 1, 6]`.
`digit_set(slots[i], 1, 7)` returns a new number. Assign it to the slot
to change the array.

The assignment `a[i] = touch()` replaces only the selected element.
If `i = 1` and `touch()` writes `7` to `a[2]` and returns `2`, the first two
elements after the assignment are `2` and `7`.

Each read of the same element before the write sees its previous value.
With `a = [3, 4]` and `i = 1`, the update `a[i] += a[i] + i` stores
`3 + (3 + 1)`, or 7, in the first slot.

Indexed arrays can use a per-element initializer list when a published setup
loads different constants into a contiguous register bank:

```mkpro
state {
  walls: packed[1..3] = [bit_or(1.0080808, 1.7062264), bit_or(1.808, 1.6715401), bit_or(1.8088088, 1.2260335)]
}
```

The list length must match the inclusive bank range. Each item is lowered as the
initial value for the corresponding bank element, so `walls[1]`, `walls[2]`, and
`walls[3]` stay ordinary indexed state at runtime. List items may also use
`stack.X`, `stack.Y`, `stack.Z`, `stack.T`, or `stack.X2` when one bank element is
manually entered before the setup program runs.

Both forms lower to contiguous calculator registers. A constant index such as
`front_line[2].front` or `slots[2]` is resolved at compile time. A dynamic index
such as `front_line[slot].front` lowers through MK-61 indirect memory commands
(`К X->П` / `К П->X`) with a compiler-owned selector register.
Indexed assignment targets accept the same index expressions as indexed reads,
including contextual coordinate helpers such as `resources[pos.floor]`.

When an index expression is an affine form like `physical - 3` and that value
already names the physical calculator register for the selected contiguous bank
member, the compiler can use the index variable itself as the indirect selector
instead of materializing a separate bank selector.

The same direct selector reuse applies to `bank[int(selector)]` when the bank
is physically aligned with its logical indexes and `selector` is kept in
`R7..Re`: MK-61 indirect memory addressing ignores the fractional tail, so a
packed coordinate such as `3.0000008` can select register `R3` directly.

When two dynamic accesses use the same bank and the same index expression, the
lowerer keeps the first selector live. If a sibling field has a different
contiguous offset and deriving it from the cached selector is cheaper than
recomputing the index, the compiler recalls the cached selector, applies the
offset delta, and stores the sibling selector.

When three or more contiguous indexed fields share the same non-literal
initializer, setup generation may emit one indirect `R0` fill loop instead of
copying the initializer once per element. This is the compact setup shape for
generated row tables such as Treasure Hunter 2's nine packed floor rows.

When a loop stores through a running pointer and then increments it, for example
`slots[pointer + 1] = value` followed by `pointer++`, the compiler may fuse the
pair into one preincrement indirect store when the bank layout allows it.

Initial values can come from the startup stack/display registers `stack.X`,
`stack.Y`, `stack.Z`, `stack.T`, and `stack.X2`, for games where the player
enters setup values before running the program. `stack.Z` and `stack.T` rotate
the visible calculator stack during setup and restore `stack.X` before the next
input is consumed. `stack.X2` restores the hidden display-side X2 value with `.`
during setup, so it is consumed before numeric setup literals that would
overwrite the X2 restore context. Because the `F reverse` rotations used for
`stack.Z`/`stack.T` overwrite that hidden context, a single setup state may use
either `stack.X2` with `stack.X`/`stack.Y` or the visible stack inputs
`stack.X`/`stack.Y`/`stack.Z`/`stack.T`, but not `stack.X2` together with
`stack.Z` or `stack.T`:

```mkpro
  state {
    pos: coord(cave) = stack.X
    food: counter 0..99 = stack.Y
    hazard: counter 0..99 = stack.Z
    timer: counter 0..99 = stack.T
  }
```

This is a startup convention, not general register binding. Memory registers
`R0`..`Re` are allocated by the compiler; source code should not name them for
state placement.

A startup stack initializer can also declare its allowed values:

```mkpro
state {
  opener: packed = stack.X in {0, 4}
  difficulty: packed = stack.Y in {-2, 7}
}
```

Use a nonempty set of distinct integer literals from `-99999999` to `99999999`.
The domain applies to every field initialized from that slot and must fit
each field's declared numeric range, if any. Repeated domains for one slot
must agree. All five startup slots support domains, with the same X2 and
deep-stack restrictions as
ordinary startup initializers. After capturing the stack inputs, the setup
checks the domains before initializing the remaining state. An invalid input
shows an error and requires a restart of setup. The checks do not occupy main
program cells and do not restrict later keyboard reads. The setup listing
shows the allowed values; JSON reports them as `allowedSetupValues`.

For emulator runs and regression tests, use the compiler's setup block instead
of hand-writing register assignments in source. The source keeps the natural
state facts above; `mk-pro explain` reports the allocated registers and an
emulator-ready block such as:

```text
`R3=0; R0=0; Rc=20`
```

That block is generated output. It is useful for loading or comparing compiled
programs, but it should not replace high-level state declarations.

If the compiler emits an executable installer (`setupProgram` in JSON),
load and run the `Setup Listing` until it stops. Then load the `Main Listing`
with the registers intact. For example, a test such as `score >= 100` can
use a one with a negative-zero exponent (`1|-00`). The installer constructs
that value on the MK-61. Entering an ordinary `1` changes the result.

Names beginning with `__mkpro_` are reserved for compiler-internal helper
expressions. User programs should express game rules directly; generated helper
names may appear in reports, but they are not part of the source language.

## Logical Conditions

`if`, `else if`, `unless`, and `while` accept comparisons (`==`, `!=`, `<`,
`<=`, `>`, `>=`), membership tests (`item in list`), and numeric expressions.
Zero is false and any other number is true. For example, `if loaded` means
`if loaded != 0`.

The operators appear in descending order of precedence.

| Operator | Meaning | Evaluation |
| --- | --- | --- |
| `!a` | NOT | Negates one test or a parenthesized group |
| `a && b` | AND | Evaluates `b` only if `a` is true |
| `a \|\| b` | OR | Evaluates `b` only if `a` is false |

Conditions short-circuit from left to right. Once the outcome is known, the
remaining tests are skipped, including function calls and `random()`. In
this example, the division is skipped when `count == 0`.

```mkpro
if count != 0 && total / count > 10 {
  halt(1)
}
```

Parentheses change the grouping. Here a loaded boat skips both dock checks.

```mkpro
if !loaded && (boat == 1 || boat == 8) {
  pause(boat)
}
```

Unary `!` binds as tightly as unary minus. For `x = 2`, `!x + 1` gives `1`
and `!(x + 1)` gives `0`. Either operand can use negation, as in
`score + !miss` or `x <= !y`. The expression `!x == y` compares `(!x)` with
`y`. To negate the comparison, write `!(x == y)` or `x != y`.

Membership keeps its shorthand. The expression `!x in obstacles` means
`!(x in obstacles)`, while `(!x) in obstacles` looks up the value `0` or `1`.
The comparison `!=` still means
“not equal”. Writing `unless a || b` is equivalent to `if !(a || b)`.
Before each iteration, `while` starts the test again at the leftmost operand.
You can break a long condition after `&&` or `||`, or inside parentheses.

### Using test results in expressions

The comparisons `==`, `!=`, `<`, `<=`, `>`, and `>=` give `1` for true
or `0` for false. You can use the result directly in a formula, a function
argument, or an index. Arithmetic binds more tightly, so put parentheses
around a comparison before multiplying its result.

```mkpro
score += (player != prediction) * 8 - 7
hits = (a == target) + (b == target)
even = n % 2 == 0
```

The first line comes from [Guess the digit](../examples/zagaday-tsifru.mkpro).
A miss earns the player one point (`1 * 8 - 7`). A correct prediction
costs the player seven points (`0 * 8 - 7`).

After an update a counter can briefly cross its declared limit, as in
[Clock](../examples/clock.mkpro). With `i: counter 0..9 = 9`, the value
just after `i++` is 10. The condition `if i > 9` succeeds, the expression
`i > 9` returns 1 and `min(i, 9)` returns 9. At the other end, starting
with `i: counter 1..9 = 1`, the value after `i--` is 0. Then `max(i, 1)`
returns 1 and the hardware `max0(i, 1)` returns 0. The program decides
when to reset the counter.

At `i = 10`, `i % 10` gives 0 and `i %= 10` writes that zero to the counter.
If every assignment preserves the declared range, the compiler can keep
using it. For `i: counter 0..9` after `i = random(1..9)`, it reduces
`10 - (10 - i)` to `i` and `sum(i, 12, 12)` to `i + 24`. The draw runs once.
After a temporary overflow, a direct assignment like `i = 7` can restore
the range for the following arithmetic.

The compiler can simplify a second test on a comparison result. It reduces
`(n < 5) == 1` to `n < 5` and `0 == (n < 5)` to `n >= 5`.
Since the result is either `0` or `1`, `(n < 5) <= -4` always gives `0`.
In `(tick() < 5) <= -4`, the call to `tick()` still runs exactly once.

Comparisons cannot be chained. Use `low <= x && x <= high` to test a range.
Conditions with `in`, `!`, `&&`, and `||` also yield `0` or `1`.
They short-circuit in formulas just as they do in `if`. The last line
skips the division when `n` is zero.

```mkpro
hits += (shot in fleet)
score += (lives > 0 && !(pos in traps)) * 2
bonus = 10 * (n != 0 && total / n > 3)
```

A skipped conditional input leaves the prompt available for a required
input in the same expression. After `pause(7)` with `x = 0`, enter 3.
The statement `halt((x && read()) + read())` displays 3 immediately.
With `x = 2`, press `С/П` at 7, then enter 3 and 5 at the next two
stops. The result is 6. [Try both paths](../examples/README.md#a-skipped-input).

An ordinary assignment `x = n` copies the number. Write `x = n != 0`
to get `0` or `1`.

For `score += (a > b) * 8`, the compiler compares the length of the
arithmetic and conditional forms. If a branch saves steps, it emits the
same code as `if a > b { score += 8 }`. A test inside a more complex
formula may need a temporary register.

The same optimization applies to `score = score + (a > b) * 8` and
`score = (a > b) * 8 + score` when the test contains no function calls.
For `bonus = (a > b) * 8 - 7`, the compiler can choose directly between
`1` and `-7`. For `halt(score + (a > b) * 8)`, it can display `score + 8`
or `score` without storing a flag in a separate register.
With a negative factor, `score += (a > b) * -8` can subtract `8` directly.
For `halt((a > b) * 8)` the compiler can stop with either `8` or `0`.
The condition in `halt(8 * (a != 0 && a > b))` still short-circuits.

Decimal comparisons in `const` use the same arithmetic as inline formulas.
For example, `const OK = 0.1 + 0.2 == 0.3` gives `1`.

## Loops and Loop Control

Use `for` to iterate over a range, `while` to repeat while a condition holds,
and `loop` to repeat without a test at the top. This example skips 3, exits
the loop at 6, and displays the sum `1 + 2 + 4 + 5 = 12`.

```mkpro
program Sum {
  state {
    i: counter 1..10
    total: packed = 0
  }
  for i in 1..9 {
    if i == 3 { continue }
    if i > 5 { break }
    total += i
  }
  halt(total)
}
```

The range in `for i in first..last` includes both endpoints. The default
step is `1`. An explicit `step` takes a nonzero integer literal or a named
integer constant. With `const STRIDE = 2`, the loop
`for i in 5..1 step -STRIDE` visits `5`, `3`, and `1`.

| Header | Counter values in the body |
| --- | --- |
| `for i in 0..3` | 0, 1, 2, 3 |
| `for i in 1..6 step 2` | 1, 3, 5 |
| `for i in 3..1 step -1` | 3, 2, 1 |
| `for i in 3..1` | No iterations |

The counter is an ordinary variable. Declare it in `state` when using
`--strict`. The loop assigns `first` to the counter once, then evaluates
`last` on every test, including the first. A positive step tests
`i <= last` and a negative step tests `i >= last`. On normal exit the
counter holds the first value outside the range. Include that value in
the declared range of a `counter` field.

After `for i in 3..1 step -1 { r += i }`, `i` is zero. If a function
runs this loop and then executes `return 7`, its caller receives `7`
and observes the same zero in `i`.

An update in the body is visible on the next iteration. Starting from
`j = 5` and `x = 0`, three iterations of `j--` followed by `x += j` leave
`j = 2` and `x = 9`. All assignments on the taken path through an `if`
remain visible after the branch, even when the last one copies another
variable. See [loop and branch stores](../examples/README.md#loop-and-branch-stores).

- `break` immediately exits the innermost loop. A `for` counter keeps its
  current value.
- `continue` skips the rest of the iteration. A `for` loop takes its step
  and tests the bound again. A `while` loop re-evaluates its condition.
  A `loop` jumps to the start of its body.

In `for i in 1..1 { if i == x { break } }`, the counter stays at 1
when `x = 1`. When `x = 4`, the loop finishes the iteration and steps
to 2. Even a single iteration can leave two different counter values.

Both statements work inside `if`, `unless`, and `match` arms. Using either
outside a loop is an error. A function cannot break or continue a loop in
its caller.

## Terminal Functions

A function without `return` can accept several arguments. For example,
given `fn finish(a, b) { halt(a + b) }`, calling `finish(2, 3)` displays
`5`. Arguments are evaluated once each, from left to right. A function
can use a parameter several times, as in `fn square(a) { halt(a * a) }`.

Separate arguments with commas. A function without parameters takes
`()`. Leading, doubled and trailing commas are errors in calls,
array initializers and `match` labels. For instance, `finish(2,,3)`
contains an empty argument.

Each call must supply exactly one argument per parameter. The compiler
rejects `finish(2)` and `finish(2, 3, 4)` even in an unreachable branch.
Call a function without `return` as a statement. For `result = add(2, 3)`
the function must produce a value, as in `fn add(a, b) { return a + b }`.

Terminal outcomes are ordinary functions. Put the final display/halt sequence in
a named function and call that function like any other action:

```mkpro
fn safe_landing() {
  halt(777)
}

fn crash() {
  halt(666)
}

fn touchdown() {
  if abs(speed) <= 5 {
    safe_landing()
  } else {
    crash()
  }
}
```

Multi-way conditionals use `else if`; it is equivalent to an `else` branch that
contains another `if`, but keeps source code flatter:

```mkpro
fn teleport_to_vault() {
  if charges >= 10 {
    charges -= 10
    pos = random(station)
    resolve_room()
  } else if charges >= 5 {
    charges -= 5
    pos = random(station)
    resolve_room()
  } else {
    caught()
  }
}
```

Use `halt(value)` when the terminal display is a value, and `halt("text")` for
a terminal calculator video literal such as `halt("ЕГГОГ")` or
`halt("8СГ-Е-78")`. Do not write `pause(...); halt()` for one final screen:
that describes two source-level effects even if a specific lowering can fuse
some cases. The compiler enforces this as a style lint: a `pause(...)`
immediately followed by a bare `halt()` adds a note to `report.warnings`. Single-use terminal functions are inlined, and shared terminal
functions can be lowered as direct jumps by the optimizer, so authors do not
need a separate terminal form for layout reasons. Function names must be unique,
and a call must reference a declared function.

## Value-Returning Functions (`return`)

An `fn` whose body contains `return expr` is a **value-returning function**: it
computes a value and hands it back to the caller. Such functions can be used in
expression position, including nested inside larger expressions and inside other
functions.

A return value can be a comparison or a remainder. With
`fn large(x) { return x > 4 }`, the call `large(2)` yields `0`. With
`fn remainder(x) { return x % 2 }`, `remainder(7)` yields `1`. The compiler
can inline the expression before reserving a parameter register. The argument
is still evaluated once. With several calls to a short function such
as `sqr` below, the compiler can inline each call. Each square takes
one instruction in X.

```mkpro
fn sqr(n) {
  return n ^ 2
}

fn sum_of_squares(x, y) {
  return sqr(x) + sqr(y)
}

loop {
  x = read()
  y = read()
  result = sum_of_squares(x, y)
  halt(result)
}
```

For a function such as `fn square(x) { return x ^ 2 }`, the compiler can
inline the square as one `F x²` instruction in X at each call site.
The same applies to `x ** 2`, `pow(x, 2)` and `x * x`. Even with the
body `return x * x`, calling `square(read())` asks for just one input.

A parameter holds a local copy of its argument. In
[Functions Demo](../examples/functions-demo.mkpro), the `x` and `y` parameters
of `sum_of_squares` shadow the fields of the same names in `state`. With inputs
3 and 4 the function returns 25. Adding `x++` before `return` would change
the result to 32 and leave the field `x` at 3.

Semantics and rules:

- A function returns its value in X. When the compiler keeps a separate
  subroutine, `ПП` calls it and `В/О` returns to the caller. The expression
  `result = f(x)` stores X in `result` and `a + f(x)` adds X to `a`.
- A value-returning function must `return` on **every** control path. End each
  branch of an `if`/`match` with `return` (or `halt`); a function that can fall
  off the end is a compile error.
- `return` is only valid inside an `fn`. Inside a loop it exits the function.
  Use `break` to leave just the innermost loop.
- Tail recursion is supported. A recursive cycle is accepted only when every call
  in the cycle is the whole `return other_fn(...)` expression; the compiler lowers
  that tail call to `БП`, so it does not consume another return-stack frame.
  Non-tail recursion, such as `return f(n) + 1`, is rejected because the MK-61
  keeps only a five-level subroutine return stack.
- Calling a value-returning function as a plain statement is allowed; its result
  is simply discarded.

When functions change state, left-to-right evaluation matters. Starting
with `n = 0`, the first call to `tick()` returns `1` and the second returns
`2`. This program displays `12`. Replacing the last statement with
`halt(10 * n + tick())` gives `1` because the compiler saves the value
read from `n` before the call.

A call still changes state when its result goes unused. For example,
`tmp = tick()` increments the counter even if the next statement
overwrites `tmp`. In `while i <= bound() { i++ }`, starting at `i = 1`
with `bound()` returning `3`, the function runs four times. The final
test at `i = 4` ends the loop. In `match bound() { … }` it runs once.

```mkpro
program Calls {
  state { n: packed = 0 }
  fn tick() {
    n++
    return n
  }
  halt(10 * tick() + tick())
}
```

Builtin function names are case-insensitive. With inputs 3 and 2, both
`READ() - read()` and `read() - read()` give 1. The expression
`DIGIT_SET(random(1..9), 1, 0)` draws once and returns 0.
User function names are case-sensitive.

When a function has the exact name of a builtin, explicit calls use the
user definition for both literal and variable arguments. With
`fn abs(x) { return 7 }`, both `abs(-3)` and `abs(n)` give `7`.
The same rule applies inside loops. In the example above, both calls to
`sqr` use the declared function and `^` retains its usual meaning. Changing
the body of `sqr` to `return 7` gives 14 for inputs 3 and 4. An unused
function declaration has no effect on a program's result.
User functions are unavailable in `const` expressions and `state`
initializers. Assign the result of a call in the program body instead.

## Boards And Cell Sets

Declare the board directly inside `program`, outside `state`. Give the board
a name and two inclusive coordinate ranges. Use that name in the types of
the fields that track the game.

```mkpro
board ocean(0..9, 0..9)

state {
  player_shot: coord(ocean)
  enemy_ships: counter 1..99 = stack.X
  enemy_fleet: cells(ocean) = random_unique(enemy_ships)
}
```

`ocean` defines a 10×10 coordinate system. The game stores the current shot
in `player_shot`, the occupied cells in `enemy_fleet`, and the number of ships
left in `enemy_ships`. Those values can change while the board stays fixed.

On a two-dimensional board enter `10 * y + x`. Cell `32` has `x = 2` and
`y = 3`. On a single row or column enter just the varying coordinate.
For `board river(0..9, 1..1)` the input is a digit from `0` to `9`.

Adding a cell with `enemy_fleet += player_shot`, testing `player_shot in
enemy_fleet`, and removing it with `enemy_fleet -= player_shot` all address
the same square. Repeated additions or removals have no further effect.
A 10×10 set uses four consecutive registers of 25 squares each. Other
two-dimensional boards use the same representation when their coordinates
outgrow a single register. Both coordinates must be decimal digits.

Use `0` for an empty set. With `random()` the population can vary.
On `(0..9, 0..9)`, `random_unique(count)` places exactly `count` pieces.
Declare a counter with bounds inside `1..100` initialized from `stack.X`
or `stack.Y`. Supply a count in that range before starting setup.
Setup visits each square once. With `k` pieces and `n` squares left, it
occupies the next square if `random() * n < k`. The counter retains its
initial value. Decrement it separately after a hit.

For a short list with a fixed number of coordinates use
`coord_list(domain, count)`. This example always places nine foxes.

```mkpro
board field(0..9, 0..9)

state {
  cell: coord(field)
  foxes: coord_list(field, 9) = random_unique()
  bearing: counter 0..9 = 0
}

loop {
  cell = read()

  if cell in foxes {
    found_fox()
  }

  bearing = line_count(foxes, cell)
  pause("--", cell:02, "--", bearing)
}
```

Each coordinate occupies a register. Use `0` to clear the registers.
For a list, write `random_unique()` with no argument. Setup takes the count
from the declaration and retries collisions. The number of foxes is fixed
in `examples/fox-hunt-mk61.mkpro`. The player supplies the count at
startup in `examples/fox-hunt-100.mkpro`.

Board queries should name the geometric operation directly:

```mkpro
fn scan_foxes() {
  bearing = line_count(foxes, cell)
}

fn reveal_safe_cell() {
  clue = neighbor_count(mines, probe)
}
```

`line_count(cells, cell)` is the fox-hunt style row/column/diagonal count.
`neighbor_count(cells, cell)` is the Minesweeper-style 8-neighbor count. They
lower into ordinary mask/digit expressions, after which the optimizer can choose
shared arithmetic, masks, decimal digits, or a query tail.

A single row or column has just one line. On `board f(0..0, 0..6)` with
only `6` marked, both `line_count(m, 0)` and `line_count(m, 6)` return `1`.
For rectangles from 2×2 to 4×4, the result is the largest number of marks
on any one line through the cell. On `board f(4..5, 5..6)` with marks at
`54` and `55`, the answer for `54` is `2`. Each line counts the cell itself once.

On 9×9 and 10×10 boards `line_count` counts all marked cells in the
row, column and both diagonals through the query point. A marked query
point contributes one to the total. On `board f(0..9, 0..9)` with cells
`1` and `2` marked, querying cell `1` gives `2` whether the coordinate
is literal or entered at the keyboard. Diagonals stop at the board edge.

Start with an empty set `m`. After `m += a` and `m -= a` it is empty
again. For any valid cell `q`, the expressions `q in m`,
`line_count(m, q)` and `neighbor_count(m, q)` all give zero. Reading
the two coordinates still takes two inputs even if the answer is known.

On a 2×2 board any two distinct cells are neighbors. Add `a` and `b`
to an empty set. Then `line_count(m, q)` gives 2 if `a != b` and `q`
is one of the marked cells. Otherwise it gives 1. Adding a cell twice
marks it once. For a final query on
[two marks](../examples/README.md#two-marks-on-a-small-board), the
compiler can compare coordinates directly.

This shortcut also applies inside `halt(1 + line_count(m, q))`. Mark
0 and 1, then query 0 to get 3 or 11 to get 2. On an empty board
`line_count(m, q)` itself gives 0.

`neighbor_count` excludes the cell itself and all positions off the board.
On `board f(0..1, 0..1)`, marking only cell `0` gives zero occupied
neighbors for `0` and one for `11`. Adjacent coordinates differ by one
on both single-column and single-row boards.

A query evaluates its coordinate once. On `board f(1..2, 1..2)` with
only cell `11` marked, `neighbor_count(m, random(12..12))` returns `1`
and consumes one draw. `line_count(m, 12)` also returns `1` because
the two cells share a row.

For a row or column of up to seven cells, the compiler can use one mantissa
digit per cell. On `board field(0..6, 0..0)`, start with an empty set and
run `marks += 0`. Now `0 in marks` yields `1` and `6 in marks` yields `0`.
Adding the same cell again has no effect. Running `marks -= 0` clears only
that cell.

MK-61 bit operations work on mantissas. The masks for the first three
positions can be `11`, `101` and `1001`. The numbers `1`, `10` and `100` all
have the same mantissa. After `К ∧`, the fractional part indicates a hit.

## Example Programs

The top-level repository examples are runnable MK-Pro programs:

- `basic.mkpro`, `human.mkpro`, and `tiny-game.mkpro` are small syntax and control-flow
  examples.
- `lunar.mkpro` is a numeric counter game with touchdown functions.
- `99-bottles.mkpro` is a direct port of the Bolknote beer demo.
- `alaram.mkpro`, `cave-sketch.mkpro`, `dangerous-loading.mkpro`,
  `dungeon.mkpro`, `game-100-pig.mkpro`, `minesweeper-9x9.mkpro`,
  `raja-yoga.mkpro`, and `sea-battle.mkpro` are game
  ports that lower through ordinary IR and fit within their references.

Source-level board and
cell queries are part of the language surface, not a separate draft bucket.

## Board Domains

Write `board name(x_range, y_range)` for a rectangular board. Both ranges
include their endpoints and must run from low to high.

```mkpro
board field(0..9, 0..9)
```

For a generated board, write `board name(encoding)`. The encoding defines how
to interpret positions.

```mkpro
board giant_country(decimal_player)
```

In [Giants Country](../examples/giants-country.mkpro),
`plans: cells(giant_country) = random()` generates a room plan of up to
eight digits. The units digit holds the code for the first room.

This is a semantic commitment, not a storage hint: if the compiler has no lowerer
for that board operation, it rejects the program instead of selecting a canned
game template.
Current compact board encodings are `corridor_plan`, `decimal_player`,
`floor_plan`, `packed_decimal_zero_run`, `pier_to_ship`, and `row_scan`.

Movement is plain coordinate arithmetic on the packed position. Pick the delta
that matches the board's encoding and add it to the coordinate:

```mkpro
fn move_south() {
  player = player + 1
  cave_screen()
}

fn move_dir(dir) {
  next = player + dir
  if next in walls {
    blocked = next
    pause(0)
  }
  else {
    player = next
  }
}
```

Generic grid boards (`row_scan`) use integer deltas: `+1`/`-1` step the ones digit,
`+10`/`-10` step the tens digit, and `+100`/`-100` step the hundreds digit. The
`packed_decimal_zero_run` encoding packs its coordinate as a decimal with zero-run
spacing, so its moves are small fractional deltas (for example `+0.0000002`). Use
the ordinary update form `pos += expr` when the movement amount is computed.
If a function needs to remember a blocked destination, write that as normal state:
`next = player + dir`, then assign `blocked = next` only in the branch where a
wall was actually hit.

Board queries use the same expression position as ordinary formulas:

```mkpro
fn inspect_cell() {
  tile = cell_at(cave, pos)
}

fn move_monster() {
  threat = random(harbor)
}
```

`cell_at(board, pos)` reads the generated tile/event code for a board position.
`random(board)` draws a coordinate from that board domain.

On a two-dimensional board the tens digit is `y` and the units digit is `x`.
The possible coordinates on `board f(0..2, 0..2)` are `0, 1, 2, 10, 11, 12,
20, 21, 22`. On `board g(1..2, 1..2)` they are `11, 12, 21, 22`. In the
main program `random(f)` consumes one draw. A single row or column
uses the coordinate along the varying axis.

## Formulas

Use `E` for a decimal exponent. `1.2E-10`, `1.2 / 1E10` and a constant
defined as `const SMALL = 1.2 / 1E10` give the same value.
`1E-13 * 2` gives `2E-13`. The MK-61 stores eight mantissa digits.
Leading zeros locate the decimal point. Loading a register with
`0.12345678` or `1.2345678E-1` gives the same value, and `0.00000001`
equals `1E-8`.
Both the exponent after `E` and the normalized exponent must be between
−99 and 99. The compiler rejects `1E-100`, `10E99` and `0.1E-99`.
The literal `0E2` is zero and `000000009E0` is nine.
The mantissa and exponent have independent signs, so `(-1E-8) ^ 1`
remains a negative fraction. Setup can enter `999999990.0` as `99999999E1`.
The value `1E-13` is distinct from zero even when selecting between
`halt(0)` and `halt(1E-13)`.

The same limits apply without `E`. A decimal point followed by 98 zeroes
and a 1 gives `1E-99`. One more zero puts the literal out of range.
An integer can have at most 100 digits excluding leading zeroes.

The MK-61 aligns the operands before addition and subtraction. Comparisons
test the sign of the difference. For example, `9.9999999 - 10` gives 0 and
`9.9999999 == 10` gives 1. The compiler applies this rule to constants too.
At a rounding boundary the order matters. The result of `10 - 9.9999995`
is `1E-6`, while `9.9999995 - 10` gives 0.
With `x = 9.9999995`, `10 > x` gives 1 and `if 10 > x` takes the branch.
Swapping the operands changes the rounding, so `x < 10` gives 0 here.

Parentheses control the order of operations, which matters for rounding
on the MK-61. With `a` set to `1` and both `b` and `c` set to `1E12`,
`a + (b - c)` gives `1`.
In `a + b - c`, the first addition loses the unit and the result is `0`.
Both `a + b - b` and `a + 1E12 - 1E12` also give `0`. Use `a + (b - b)`
to subtract the equal values first and obtain `1`.
The compiler combines the two minus signs in `a - -(b - c)` to produce
`a + (b - c)`, preserving the evaluation order of `b` and `c`.

When all intermediate results are exact, the compiler can regroup terms.
For `i: counter 0..9`, it can simplify `10 - (10 - i)` to `i`,
`12 + (12 + i)` to `i + 24`, and `1234 == 1234 - i` to `i == 0`.
If `i` is known to stay at `1`, the results are `1`, `25` and `0`.
In that case `digit_set(1234, i, 7)` also has a known result of `1237`.

For `i` and `j` declared as `counter 1..9`, the compiler can also use
these identities while the bounds hold and intermediate results are exact.

| Expression | Equivalent expression |
|---|---|
| `min(i, max(i, j))` | `i` |
| `digit_set(10*i + j, 1, digit_at(10*i + j, 1))` | `10*i + j` |
| `grid_norm(i + 9, 9)` | `i` |
| `near_any(i, 1, 4, 5, 6) >= 0` | `abs(i - 5) <= 2` |
| `int(i / 2) * 2 + i % 2` | `i` |
| `min(i, j) == max(i, j)` | `i == j` |
| `i ^ 2 + j ^ 2 - 2 * i * j` | `(i - j) ^ 2` |
| `i % 4 % 2` | `i % 2` |
| `digit_at(digit_set(12, 1, i), 1)` | `i` |
| `eq_any(i, 3, 4, 5, 6, 7) == 0` | `abs(i - 5) <= 2` |

The last rule requires every integer between the endpoints. For nested
remainders, the outer divisor must divide the inner one exactly. At
`i = 5`, for example, `i % 3 % 2` gives 0 while `i % 2` gives 1.
For `x` and `y` in 1 through 5, `min(frac(y / 4), y)` equals
`frac(y / 4)`, and `min(x, frac(3 / 4))` equals `0.75`. The first
identity follows from the fractional part being smaller than one.
The square of a difference requires all intermediate results to fit the
mantissa exactly.

If two calls to `read()` supplied the values, both inputs are still requested.
The `near_any` test needs a contiguous set of matching integers. For example,
`near_any(i, 1, 2, 8) >= 0` gives `0` when `i = 5`.

For arbitrary `packed` values both operations matter. At `i = 1E-10`
the inner subtraction gives `10` and the outer subtraction gives `0`.
At `i = 99999991` the calculator gives `100000010` for `12 + (12 + i)`
and `100000020` for `i + 24`.

The table lists operators from highest to lowest precedence.

| Operators | Grouping | Example |
|---|---|---|
| Power `^` or `**` | Right to left | `2 ^ 3 ^ 2` gives `512` |
| Unary `-` and `!` | Right to left | `-2 ^ 2` gives `-4`, `!2 + 1` gives `1` |
| `*`, `/`, `%` | Left to right | `7 % 4 * 2` gives `6` |
| `+`, `-` | Left to right | `8 - 3 + 1` gives `6` |
| `==`, `!=`, `<`, `<=`, `>`, `>=`, `in` | No chaining | `2 + 3 > 4` gives `1` |
| `&&` | Left to right | `0 && f()` skips the call |
| `\|\|` | Left to right | `1 \|\| f()` skips the call |

```mkpro
accel = burn * 10 / fuel - 9.8
distance2 = dx ^ 2 + dy ^ 2
scale = 2 ** -3
last_digit = score % 10
```

`a ^ b` and `a ** b` are equivalent to the built-in `pow(a, b)`. If you define
`fn pow`, explicit `pow(a, b)` calls use your function. Both operators
still raise `a` to the power `b`. The compiler uses dedicated
MK-61 commands for `x ^ 2` and `10 ^ x`. A variable exponent uses the
precision of `F x^y`. Even an integer result may have a small rounding error.

In an expression `--n` means `-(-n)` and `7--n` means `7 - (-n)`.
Both leave `n` unchanged. The standalone statement `n--` decrements it.

For small fixed integer powers the compiler uses squares and products.
This includes an unchanged field initialized to a suitable exponent.
With `k: packed = 3`, entering `-3` at `halt(read() ^ k)` produces `-27`.
A runtime exponent uses the general power instruction.

A fixed exponent can come from an array element or a function. With
`a: packed[1..2] = [3, 2]`, entering `-2` at `halt(read() ^ a[1])` produces
`-8`. With `fn f() { return -3 }`, the same input at `halt(read() ^ f())`
produces `-0.125`. A write through a variable index can change the exponent,
so the compiler takes these writes into account too.

After `a[2] = 1`, the exponent in `read() ^ ((a[1] == 3) + 2)` is
still three. Entering −2 gives −8. A function used as an exponent
evaluates every argument once, including any unused argument.

With `a: packed[1..2] = [3, 4]` and an unchanged `b: packed[1..2] = [2, 1]`,
`a[b[1]] = 1` writes only to `a[2]`. The exponent `a[1]` remains 3, so
`halt(read() ^ a[1])` displays −8 for input −2.

With `fn power(t) { return 2 }`, the compiler also knows the value of
`power(1)`. Entering −2 at `halt(read() ^ power(1))` gives 4. An
argument that reads input or calls the generator retains that effect.

With `fn cube(t) { return 3 }`, the expression `read() ^ cube(read())`
requests two inputs. Entering −2 and 1 gives −8. With an unchanged
`v: packed[1..2] = [3, 4]`, the exponent in
`read() ^ ((v[1] == 3) + 2)` is also three.

For an unchanged element the same rule applies to a computed index
`a[1 + 0]`, a named initializer `[N, 2]` with `const N = 3`, or a call to
`fn power() { return a[1] }`. All three forms give `-8` for input `-2`.
If `state` initializes `i = 1` and `k = 3` and both stay unchanged,
the same input gives `-8` for `read() ^ a[i]`, `16` for `read() ^ (k + 1)`
and `-0.125` for `read() ^ (-k)`.

`a % b` computes the remainder `a - int(a / b) * b`, where `int` truncates
toward zero. The divisor must be nonzero. The remainder keeps the sign of
the dividend, so `-7 % 3` gives `-1` and `7 % -3` gives `1`.
`x % 1` is equivalent to `frac(x)`. In general, `frac(7 / 2)` gives `0.5`
while `7 % 2` gives `1`. When the quotient is exact, the compiler
can test `n % 2 == 0` using only the fractional part of the quotient.
This saves the final multiplication.

With `x: counter 1..5`, `x % 2` is either 0 or 1. The compiler can
replace `(x % 2) > x` with 0. In `(read() % 2) > 1` the call to
`read()` still requests input.

Use `%` for parity. The `К ∧` instruction in `bit_and` acts on the seven
mantissa digits after the leading digit. Both `bit_and(1, 1)` and
`bit_and(0, 1)` give `8`. For an octal digit, use `int(n / mask) % 2`
with `mask` set to `1`, `2` or `4`, as in the training loop in
[Guess the digit](../examples/zagaday-tsifru.mkpro).

For seven packed digits, apply the mask before taking the fractional part.
For example, `frac(bit_and(8.0000777, 7.7777777))` gives `0.0000777`.
The leading 8 keeps the digit positions fixed until the mask is applied.
Each digit retains its three low bits, so 8 becomes 0 and 9 becomes 1.
Seven sevens contain 21 set bits, while seven nines leave 7 set bits.
Try the [bit counting example](../examples/README.md#counting-packed-bits)
on the calculator.

Formula helpers expose useful calculator-shaped operations without requiring
raw opcodes:

```mkpro
height = pow(base, exponent)
probe = bit_has(walls, 5)
walls = bit_set(walls, 5)
walls = bit_clear(walls, 5)
walls = bit_toggle(walls, 5)

probe = cell_has(walls, x, y)
walls = cell_set(walls, x, y)
walls = cell_clear(walls, x, y)
walls = cell_toggle(walls, x, y)

code = digit_at(display_value, 2)
display_value = digit_add(display_value, 1, 7)
display_value = digit_set(display_value, 2, 9)

near = near_any(room, 1, pit1, pit2)
hit = eq_any(room, bat1, bat2)

digit = random(0..9)
die = random(1..6)
const LIMIT = 2
shift = random(-LIMIT..LIMIT)
shot = random(0..99)
```

`random(a..b)` draws **an integer from a through b, inclusive**. Each bound
can be an integer literal or a named integer `const`. Negative values and spaces
around `..` are allowed. The lower bound must be at most the upper bound.
Each bound has an absolute value of at most 99,999,999 and the range can
contain up to 100,000,000 integers. Even `random(4..4)`, which always
returns 4, advances the generator once. Defining `fn random` or `fn int`
does not affect the range form `random(a..b)`.

The compiler knows the result of `halt(9 - (3 == random(3..3)))` in advance.
It emits three instructions `К СЧ`, `8`, `С/П`. Writing `halt(8)` would skip
a draw. In `int(random(1..9))` the outer `int` is redundant. The range already
returns an integer, and both forms produce the same sequence.
The same holds for `abs(random(1..9))` and `grid_norm(random(1..9), 10)`.
Storing the draw in `n` and immediately using `pause(int(n))` also
preserves the next draw.

Inserting `x = 2` or `x = n` before `pause(int(n))` preserves that
sequence. For `n = random(1..9)`, both `!!(n % 2)` and `n % 2` give
`0, 0, 1, 1, 0, 1, 0, 0` on the first eight turns after reset.

For a game the whole sequence of rolls matters. `abs(-random(1..9))`
and `min(random(1..9), 9)` preserve the sequence from `random(1..9)`.
With a fixed `i`, `int(a[i])` needs no truncation immediately after
`a[i] = random(1..9)`. For a roll `n`, `(n ^ 1) % 2` and `n % 2` produce
the same parity sequence. Each turn still consumes one draw.

With `fn roll() { return random(1..9) }` and `n = roll()`, use
`!!(n % 2)` for odd rolls and `1 - (n % 2)` for even rolls.
Displaying either expression in a loop preserves the sequence of draws.

For `n = random(1..9)`, `n % 10` is just `n`. Displaying `n % 2` on
each iteration gives `0, 0, 1, 1, 0, 1, 0, 0` after a reset. The compiler
can use subtraction for this small range because extracting the fractional
part a second time on the MK-61 can change the next draw. In the same loop,
`pause(n % 2 == 0)` displays `1, 1, 0, 0, 1, 0, 1, 1`. The compiler can
subtract the remainder from one to test for even rolls.

Here the only remainders are `0` and `1`, so `n % 2 != 1` gives the same
sequence. In that loop `grid_norm(n, 2)` displays `2, 2, 1, 1, 2, 1, 2, 2`
and `int(n / 2)` displays `2, 3, 4, 0, 4, 4, 2, 3`. For small nonnegative
rolls, the compiler can use `(n - n % 2) / 2`, retaining the original
roll without drawing a second time.

In this loop `!(n % 2)` gives the same sequence as `n % 2 == 0`.
For these rolls `int(0.5 * n)`, `int(n * 0.5)` and `int(n / 2)` are
equivalent. After `a[2] = random(1..9)`, displaying `int(a[2])` or `a[2]`
preserves the next draw. The compiler tracks the integral value in the
bank slot because an extra truncation can disturb the MK-61 generator.

The same half-roll sequence holds when `random(1..9)` or a call to
`fn roll() { return random(1..9) }` replaces `n` directly. With
`fn odd(t) { return t % 2 }`, `!!odd(n)` gives the same parity as
`n % 2` and `!odd(n)` gives the opposite flag. After
`a[1] = random(1..9)`, both `min(a[1], 9)` and `max(a[1], 1)` preserve
the current value and the subsequent rolls.

From a reset emulator the first five rolls of `random(1..9)` are
4, 6, 9, 1, 8. A loop with `pause(random(1..9) > 4)` displays
0, 1, 1, 0, 1. For these rolls `int(int(n / 2) / 2)` equals
`int(n / 4)`. After storing a roll in `a[i]`, reading `a[i] % 2`
through the same index also preserves the sequence.

In this range `n % 2 > 0` and `n % 2 != 0` are equivalent. If you copy
the draw with `a = random(1..9)` followed by `n = a`, the compiler still
avoids a second fractional part extraction and extra `К ЗН` instructions
when testing parity. These can affect the next draw. The
[two-pause example](../examples/README.md#random-integers) displays both
the parity and the roll.

For the first five rolls 4, 6, 9, 1, 8 after reset, the expression
`int((n + 1) / 2)` gives 2, 3, 5, 1, 4. With an unchanged `k = 2`,
`int((1 + n) / k)` gives the same sequence. The compiler accounts
for effects on the next `К СЧ` when computing a remainder, sign
or absolute value too. See [rounding a roll up](../examples/README.md#rounding-a-roll-up).

In a loop immediately after `n = random(1..9)`, comparing `n > k` with
an unchanged `k = 4` gives the same sequence as `n > 4`. Displaying
`min(n, 5)` on every turn maps the first five rolls after reset
(4, 6, 9, 1, 8) to 4, 5, 5, 1, 5. Displaying `max(n, 5)` gives
5, 6, 9, 5, 8 and `abs(n - 5)` gives 1, 1, 4, 4, 3. Using the
calculator instructions `К max` or `К |x|` after a roll can change
the next result of `К СЧ`.

On those five rolls `n - 4 > 0` gives 0, 1, 1, 0, 1. With an unchanged
`k = 4`, `n % k` gives 0, 2, 1, 1, 0. Define
`fn roll() { return random(1..9) }` and display `!!(roll() % 2)` in a
loop to get 0, 0, 1, 1, 0. Each turn consumes exactly one draw.

With an unchanged field `k: packed = 4`, `min(n, k)`, `max(n, k)` and
`int(n / k)` preserve the same sequence as the literal 4. For `n` in
`1..9` both `(n - 1) % 2` and `(n + 1) % 2` test for even rolls. The
first five answers are 1, 1, 0, 0, 1. For a negative dividend remember
that the remainder has the sign of the dividend.

For these rolls `frac(n / 2) * 2` and `n % 2` are equivalent. This
depends on exact division. For example, `frac(7 / 3) * 3` gives
`0.9999999` while `7 % 3` gives 1.

The compiler calculates the width at compile time. `random(0..9)` emits the
same code as `int(random(10))`. For `random(-2..2)` it evaluates
`int(random(5)) - 2`. Ordinary `int(x)` takes one `К [x]` instruction.
An MK-61 hardware bug can trap the generator in a short cycle if `К [x]`
truncates a `К СЧ` draw. Both the main program and the installer use
`x - frac(x)` for that operation. The compiler follows draws through
variables, array elements, function arguments and return values. If an
index is unknown, the compiler accounts for every slot it might select.
An unconditional overwrite with an independent value ends that dependency.
After `x = random()`, `pause(x)` and `x = read()`, the expression
`int(x)` operates on the player's input and takes one instruction.
If the overwrite can be skipped, or another variable still holds the draw,
the compiler keeps the workaround for any use that can see the draw.

This loop makes one draw per turn, just like `pause(random(1..9))`.

```mkpro
program Roll {
  state { x: packed }
  fn draw() { return random(9) }
  loop {
    x = draw()
    pause(int(x) + 1)
  }
}
```

Even after `halt`, restarting with `В/О С/П` carries over the generator
state. In the [emulator test](../native/tests/emulator_rom_test.cpp),
six runs of `halt(random(1..9))` with `К [x]` all yield 4. With the
workaround they yield `4, 6, 9, 1, 8, 9`.

`random()` runs the MK-61 pseudorandom command `К СЧ` and yields a fraction
in `[0, 1)`. It never produces 1. Zero is possible in rare cases involving
hexadecimal digits in Y. `random(max)` computes `random() * max` and
`random(min, max)` computes `min + random() * (max - min)`. The comma form
excludes the upper bound and accepts fractional bounds. For example,
`random(0, 9)` returns a number below 9 and `int(random(0, 9))` gives an
integer from 0 through 8. `random(domain)` draws a board coordinate.

`int(1 + 2 * random(1, 1.5))` gives 3 because the value before truncation
is in `[3, 4)`. In a `state` initializer and in the main program,
`9 - int(random(2, 3))` gives 7. Each expression draws once.

`entered()` consumes the current keyboard-entered X value without emitting a new
`С/П`. Use it only immediately after an existing stop when a published MK-61 UI
expects the player to continue with calculator control keys and the program then
stores the value already sitting in X. Consecutive `entered()` assignments model
the general manual-step idiom: `a = entered(); b = entered(); c = entered()`
is entered as `A ПП B ПП C С/П`, with each `ПП` executing one more store and
the final `С/П` continuing the program. Ordinary turn input should still use
`read()`, which emits or fuses the visible input stop.

In an expression `entered()` uses the value already typed into X.
For `x = 2`, entering 3 at `pause(7)` before `halt(x - entered())` gives −1.
After `x = entered(0, 9)` the same input gives 4 at `halt(x + 1)`.
The digit 1 starts a new number. Both `halt(entered(0, 9))` and
`x = 1 + entered(0, 9)` are invalid.

`entered(min, max)` adds an inclusive integer input contract without emitting
range-checking commands. Both bounds must be finite integer literals, and the
whole call must be assigned directly to a bounded `counter` whose declared
range contains them. The compiler records this contract for generic manual-entry
and post-layout proofs. Plain `entered()` remains valid, but deliberately has an
unknown input domain and therefore cannot justify optimizations that require an
exhaustive set of entered values.

When a computation uses the previous and current draws together, the compiler
can keep the previous one on the stack. This works for `seed = random()` and
`seed = random(0, 1, seed)`, including updates inside a one-statement helper.

`random(min, max, seed)` evaluates the seed once and supplies it to the
generator in Y before scaling the draw. Both bounds must be finite constants
with `min <= max`. The compiler can keep the single `К [x]` instruction
if every draw in the main program has the form `seed = random(0, n, seed)`
with a positive integer literal `n`. The same field always feeds the
previous untruncated sample back to Y. See [Rambo III](../examples/rambo-iii.mkpro).
An intervening write, a constant seed or an unseeded draw prevents this
optimization. The calculator also retains hidden generator state.

The general form of `pow(base, exponent)` uses `F x^y`.
`bit_mask(index)` addresses 28 bits in the seven fractional mantissa digits.
Indices `0`, `1`, `2`, `3` and `4` yield `8.1`, `8.2`, `8.4`, `8.8`
and `8.01` respectively. The leading `8` anchors the digits. The last valid
index is `27`. The call `bit_has(bit_mask(4), 4)` returns `1` and
`bit_has(bit_mask(4), 0)` returns `0`. For board cells use `in`, `+=` and `-=`.

Equality, inequality and an exact `match` label compare all 28 bits of
two masks. The first fractional digits of `bit_set(8.02, 7)` are `0A`,
while `bit_mask(0)` starts with `10`. These differ even though MK-61
decimal subtraction gives zero. `bit_xor(a, b) == 8` compares the digits
without a carry.

The same comparison works in `state` and in the program body. After
`x = bit_set(8.02, 7)`, `x == bit_mask(0)` gives zero even if `x` used
to hold a number. For a constant index the compiler tracks the individual
array element. If every call to `fn equal(p, q) { return p == q }`
passes two masks, it compares their bits. As a `match` label, `8 + 0.1`
has the same meaning as `8.1`.

A stored mask retains its representation across `pause` and `preview`.
A bit comparison also applies when both branches assign a mask. Writing
an ordinary number changes the next comparison. A parameter with the same
name in another function has no effect. Both `sum(8, 0.1)` and `-(-8.1)`
also denote the mask `8.1`.

Only paths that reach the comparison contribute values. If one branch
ends in `halt`, a mask assignment in the other branch suffices.
After an unconditional `loop`, the exits through `break` determine the
value. The compiler also tracks mask stores in procedures and mask
arguments at call sites. With a fixed `i = 1`, both `a[1 + 0]` and
`a[i]` refer to the same slot.

After `a[i] = bit_set(8.02, 7)`, the comparison `a[i] == 8.1` gives 0
even if other slots hold ordinary numbers. Changing the index or writing
to the array can invalidate this conclusion. A function that returns
a mask on every reachable return path also yields a mask for comparison.

If one path returns a number and another a mask, comparing the call
to a mask first tests numeric equality. On a tie the compiler also checks
the bits. This distinguishes both `7.1` and `8.0A` from `8.1` while
evaluating the call once. This also applies to `!=`, to a stored result,
and to an exact `match` label. In a two-slot array, a write to
`a[3 - i]` preserves the mask in `a[i]` for either `i = 1` or `i = 2`.

If `x` holds that result, `x == x` gives 1 on either path. Mask digits
also matter for keyboard input. Enter `8.1` at `y = read()` and
`bit_set(8.02, 7) == y` gives 0 because the mask on the left is `8.0A`.

Store this mask in `x` and use `x` as a label in `match y`. It also
misses the keyboard value `8.1`. With `fn id(t) { return t }`,
`x == id(x)` gives 1 even when different paths assign either a number
or a mask to `x`.

After `x = 1` and `y = 1`, `x == y` gives 1. If both variables receive
the same number from the keyboard, `x -= y` inside `if x == y` leaves
zero in `x`.

A loop that leaves a mask untouched preserves its comparison rule.
An unreachable write inside `if 0` or a call from an unused function
does not affect it. If all slots hold masks, a read through any valid
variable index `a[i]` yields a mask as well.

When a function reads `x` from `state`, the bit comparison applies if
`x` holds a mask at every call. In the [procedure example](../examples/README.md#a-mask-returned-through-a-procedure),
`fill` stores its argument in `x` and the next function reads it.
A single subtraction suffices when both words contain only decimal
digits. For example, each fractional digit of `bit_and(v, 9.5555555)`
is 0, 1, 4 or 5.

The compiler can evaluate masks with constant indices at compile time.
In an initializer or in the main program, `bit_or(bit_mask(0), bit_mask(1))`
gives `8.3`. The comparison `2 < bit_mask(1)` gives 1 and
`9 - bit_has(bit_mask(0), 0)` gives 8. On `board f(0..1, 0..1)` with only
cell 0 marked in `m`, both `9 - neighbor_count(m, 1)` and
`9 - line_count(m, 1)` also give 8.

`bit_and(left, right)` and `bit_not(value)` are also supported and lower to the
bitwise logical operations (`К ∧`, `К ИНВ`) in the same expression family.
`bit_or(left, right)` and `bit_xor(left, right)` are supported as well.
Single-argument math and transcendental helpers include `abs`, `sign`, `int`,
`frac`, `sqr`, `inv`, `sqrt`, `lg`, `ln`, `exp`, `sin`, `cos`, `tg`,
`asin`, `acos`, `atg`, `to_min`, `to_sec`, `from_sec`, and `from_min`.
`sqr(x)`, `x * x`, and `pow(x, 2)` lower through the dedicated MK-61 `F x^2`
opcode when the source expression can be evaluated once safely. `pow(base,
exponent)` is explicit two-argument power. `pow(10, exponent)` uses the
dedicated MK-61 `F 10^x` opcode, just like `pow10(exponent)`.
`pow10(k)` is available as a convenience helper for decimal-digit scaling and is
used by board and packed-row logic throughout the examples. Constant decimal
powers such as `pow10(4)` and literal `10000` are materialized through MK-61
`F 10^x` when that is shorter than digit entry.

`grid_norm(value, width)` and `grid_wrap(value, width)` truncate toward zero
and wrap the coordinate into `1..width`. The width defaults to four and
must be a positive integer literal of at most eight decimal digits. Exact
multiples and zero map to `width`. For example, `grid_norm(-5.9)` returns
`3` and `grid_norm(0)` returns `4`.

For integer parts in `-99999999..99999999` the result uses the integer
remainder. In particular, `grid_norm(9999997)` returns `1` and
`grid_norm(9999999)` returns `3`. Beyond this range the MK-61 can lose
low digits. In [4×4 tic-tac-toe](../examples/tic-tac-toe-4x4.mkpro) the
local function `wrap` uses `frac` to reproduce the original program's
quotient rounding. It returns `0.8` for `9999997`.

The reference interpreter enforces the same limit for both functions.
It expects `8` from `grid_norm(99999998, 9)` and reports `Unsupported`
for `grid_norm(1E8, 9)`. An exact result is outside the contract there.
For an array `a: packed[1..3]`, the compiler rejects `a[grid_norm(1E9)]`
because it cannot establish a valid slot for that constant.

`sum(a, b, c)` adds from left to right, like `a + b + c`.
With `a: counter 0..9 = 7`, the compiler reduces `sum(a, 12, 12)` to
`a + 24`. When the intermediate sum could round, it keeps both additions.
For example, with `a: packed` set to `99999991`, the result is `100000010`.

`1 / x` lowers through the MK-61 reciprocal opcode (`F 1/x`), matching
`inv(x)`.

`max(a, b)` returns the greater number and `min(a, b)` the lesser. Both
evaluate each argument once and compare zero in the usual way.

Swapping two numbers preserves the result even when their decimal
exponents differ by 100. For example, `min(1E-99, 10)` gives `1E-99` and
`max(-0.1, -1E99)` gives `-0.1`. The ROM's `К max` can misorder these
pairs. The compiler checks the exponent gap as well as zero handling
when choosing a shorter sequence.

Suppose `x` and `y` are in `1..5` and `r` stays at least 5 through
every `match` arm and subsequent update. Then `min(min(r, x), y + y)`
equals `min(x, y + y)`. In [this example](../examples/README.md#bounds-after-a-match)
the compiler removes the calculation of `r` and keeps both inputs.

With `x: counter 1..5` and `r: packed = 1`, adding `min(x, r)`
always increases `r` by 1. In the [example with a pause](../examples/README.md#an-exact-value-across-a-pause)
the compiler computes `r = 2.25` in advance. Both reads and the pause
remain. An overwritten assignment can disappear if it has no effect
on later computations and requires no input, draw or other side effect.

`max0(a, b)` follows the MK-61 `К max` instruction. Its companion
`min0(a, b)` computes `-max0(-a, -b)`. Both return zero if either argument
is zero. Use these forms when porting a listing that relies on this behavior.

| Arguments | `max` | `max0` | `min` | `min0` |
| --- | ---: | ---: | ---: | ---: |
| `5, 0` | 5 | 0 | 0 | 0 |
| `-5, 0` | 0 | 0 | -5 | 0 |
| `-5, 3` | 3 | 3 | -5 | -5 |

Both `min` and `max` select one of the original operands. With `x = 9.9999995`
and `y = 10`, the MK-61 rounds `x - y` to zero. Even here `min(x, y)`
returns `9.9999995` and `max(x, y)` returns `10` in either argument order.

To save cells, the compiler selects the shorter form whenever it can prove
equivalence from the operand ranges. For two counters in `1..7`,
`max(a, b)` takes just one `К max` instruction after loading the operands.
For two counters in `0..7`, the shortcut is valid for `min` alone.

If the program never changes `a: packed = -4` and `b: packed = -1`, the
compiler can evaluate the entire expression `b * max(3, a)` at compile time.
Then `halt(b * max(3, a))` takes two cells to load `-3` and stop.

With `i: counter 1..9` and `j: counter 0..9`, `digit_set(i, 1, j)` reduces
to `j`. The two digits of `digit_set(i * 10 + j, 2, j)` are identical, so
the compiler emits `11 * j`. The sum `max(i, j) + min(i, j)` reduces to
`i + j` and the product `max(i, j) * min(i, j)` to `i * j`.
Both calls to `read()` for `i` and `j` still run.

For `b: counter 0..99`, `digit_set(b, 1, 0)` takes two places in a
composite display. With input `42`, `halt(1, digit_set(b, 1, 0))` shows
`140` without an explicit `:02` format.

A write to an array element can put it outside the declared range. If `a[1]` holds 9, then after `a[1]++` the expression
`a[1] % 10` gives 0.

In [labyrinth777](../examples/labyrinth777.mkpro) a move changes a coordinate
in `1..7` by one cell. The expression `min(max(room + delta, 1), SIDE)` keeps
the player in place at either edge. For an integer candidate in `0..8`, the
compiler uses the compact correction from the
[original MK-61 listing](../games/adventure/labyrinth777.txt#L81-L86).

Sometimes you also need to know how far the player actually moved. Suppose
`index` is in `2..4`. After adding one and clamping the proposed position
to that range, `proposed - index` is 1 at positions 2 and 3 and 0 at
position 4. The compiler can compute this displacement as `sign(4 - index)`.
For a step of `-1`, it can use `sign(2 - index)`. A user function named
`sign` only affects explicit calls in your source.

`pi()` is a zero-argument helper (`F pi`). `e()` emits `1; F e^x`, the shortest
dedicated MK-61 path for Euler's number.

Packed digit helpers use one-based indexes from the right: `digit_at(value, 1)`
is the units digit, `digit_at(value, 2)` is the tens digit. `digit_add` adds a
digit at that position, while `digit_set` first removes the old digit at that
position and then inserts the new one.

The position in `digit_at`, `digit_add` and `digit_set` must be an
integer. The compiler rejects a provably fractional position such as
`3 / 2`. If the position depends on input, the program must ensure it
is integral.

`digit_set`, `eq_any` and `near_any` evaluate each argument once, from
left to right. In `digit_set(1234, read(), 7)`, entering `2` at the
single prompt gives `1274`. The expression `digit_set(random(1..9), 1, 0)`
draws one random number and always returns zero.

For source-shaped four-line registers whose units digit is reserved and line
digits begin at `10^1`, `packed_digit(value, index)` reads through
`frac(value / pow10(index))`, `packed_add(value, index, delta)` adds
`delta * pow10(index)`. Write `packed_score(value, index, center)` for
`sqr(packed_digit(value, index) - center)`. The center is mandatory; migrate
older two-argument calls by supplying the intended center explicitly. The
compiler may share a helper only for a common exact literal center. Different
centers and computed operands retain their own arithmetic and rounding order.

`digit_at(234, 2)` returns the digit `3`, while `packed_digit(234, 2)` returns
the fraction `0.34`. Thus `packed_score(234, 2, 0.3)` is `0.0016` in both
a state initializer and the main program.

Small coordinate-set helpers are ordinary expression macros. `near_any(value,
radius, a, b, ...) >= 0` means at least one candidate is within `radius`;
`near_any(...) < 0` means none are. `eq_any(value, a, b, ...) == 0` means the
value equals at least one candidate; `eq_any(...) != 0` means it equals none.

For `i` and `j` declared as `counter 1..9`, the compiler can shorten these
expressions. It preserves input effects. If the program reads both digits,
both prompts remain even when the second digit overwrites the first one.

| Expression | Equivalent for these ranges |
|---|---|
| `max(i, j) - min(i, j)` | `abs(i - j)` |
| `digit_set(digit_set(12, 1, i), 1, j)` | `10 + j` |
| `eq_any(i, 1, 2, 3) == 0` | `i <= 3` |
| `i > j \|\| i < j` | `i != j` |

### Intermediate values and the display

Enter `x = 0.99999999`. The MK-61 gives `1.9999999` for `x / 0.5`
and `2` for `x * 2`. Replacing division with multiplication by the
reciprocal therefore requires an exactness proof. This matters even
in `int(x / 0.5)`, which gives one.

With `x = y = 1E-50` the product has exponent −100. The condition
`if sqr(x) > 0` succeeds and the comparison used as a value gives 1.
For `fn mul(t) { return t * y }`, the expressions `sign(-mul(x))` and
`sign(mul(x) / mul(x))` give −1 and 1. The compiler can inline this
formula to prevent the return instruction from clearing the product.

For `x = 1E-50`, `sign(0 - sqr(x))` gives −1 and
`sign(min(sqr(x), x))` gives 1. The intermediate quotient `x / 1E51`
is `1E-101`. Its integer part is zero and its fractional part is
positive. The MK-61 instructions `К [x]` and `К {x}` misinterpret that
exponent. The compiler accounts for small quotients when dividing
keyboard input. For `x = 1E-99`, `halt(x % 100)` displays `1E-99`.

Define `fn tenth(t) { return t / 10 }` and enter `1E-99` in `x`.
Both `sign(tenth(tenth(x)))` and `sign(min(x / 10, 3))` give 1.
The quotient `x / 10` has exponent −100. The two exponent digits
compared by `К max` can make −100 look like 0, so the compiler keeps
this quotient on the stack when selecting the minimum.

With `x = 1E-50` and an unchanged field `y = 1E-51` the product
`x * y` retains its sign inside an expression. Both `int(x * y)` and
`digit_at(x * y, 1)` give 0, while `frac(x * y) * 1E50` gives `1E-51`.
The sign of `-(x ^ 3)` is −1. Both `sqr(x) % 4.5` and
`min(sqr(x), z)` are positive when you enter 2 for `z`.

Negating the second factor keeps the sign of the fraction. With
the same `x` and `y`, `sign(frac(x * -y))` gives −1.

At `x = 1E-50`, both `sign((x / 1E51) % 1)` and
`sign(min(sqr(x), 0.1))` give 1. Storing such a small intermediate
in a state field can turn it into zero. Successive scale changes
also matter. At `x = 1E-99`, the integer part of `x * 0.1 * 0.1` is zero.

Enter `1E-50` in `x`. The screen at `pause(x ^ 2)` shows zero, yet
`sign(x ^ 2)` gives `1` and `(x ^ 2) * 1E50` recovers `1E-50`. An
intermediate result can retain an order outside the range of the display.
Keep the original input and recompute the square after the pause. Storing
the square in a register and recalling it after the stop yields zero.
Entering `1E-8` with `ВП` and evaluating `-sqr(x)` gives `-1E-16`.

For `x = 1E-50`, `sign(-sqr(x))` gives −1, `sign(min(sqr(x), 1))` gives 1,
and `abs(-sqr(x)) * 1E50` recovers `1E-50` within one expression.
For the same input, `sign(-(x / 1E50))` gives −1 and
`min(sqr(x), 2) * 1E50` recovers `1E-50`. Both
`(x ^ 2) == (x ^ 2)` and `sqr(x) / sqr(x)` give 1 on this input.
For `x = 0` the quotient still involves division by zero.

For `x = 1E-50` and `z = 2`, `sign(-frac(sqr(x)))` gives −1.
Both `sign(sqr(x) % (z + 1))` and `sign(min(sqr(x), z + 1))` give 1.
For `x = 1E-99`, `sign(digit_set(x / 10 / 10, 1, 0))` also gives 1.
Replacing the zero in the units place preserves the tiny value.

Rounding also matters for `digit_set`. The calculator clears the old digit
before adding the new one. For example, `digit_set(-99999999, 8, 2)` gives
`10000001`. Combining the two operations changes how the digits align.

## Raw Blocks

Use `raw` only when a program really needs a calculator command sequence that
does not yet have a semantic helper. A raw block can appear inside a loop,
a function or a conditional branch. Each block declares its contract.

```mkpro
fn invert_sum() {
  raw {
    takes Y = left, X = right
    returns X -> result
    clobbers X, Y, X1
    code {
      +
      К ИНВ
    }
  }
}
```

`takes` loads stack inputs before the raw code. Stack inputs must be contiguous
from `X`: `Y` requires `X`, `Z` requires `Y` and `X`, and `T` requires `Z`, `Y`,
and `X`. With `takes Y = left, X = right`, the first instruction sees
`X = right` and `Y = left`.
The two slots in `takes Y = n, X = n` each receive a copy of the value.
For `takes T = 1, Z = 2, Y = 3, X = n - 3`, computing the final operand
preserves the other three. The compiler can load the literal for `T` last
and rotate the stack once. This leaves room for subtraction on the stack.
Three additions give `n + 3`.

Labels are local to the `code` block. Two blocks can each declare `done:`
and jump to it with `БП done`. The braces in `F x^{2}` and `F x^{y}` belong
to the instruction name.

`clobbers` and `code` are required. List the stack slots, registers and other
resources the commands may change. Use `clobbers none` for a block with no
such effects. Omit `takes` or `returns` when the block has no inputs or output.

Every block implicitly promises `preserves state`. Keep compiler-allocated
state registers intact. To update a field, use `returns X -> name` so the
compiler stores the final `X` after the block. The parser rejects
`clobbers state`. An explicit `preserves` list must include `state`.

Inside `code`, lines are MK-61 commands or two-digit hex opcodes understood by
the raw instruction parser, plus local labels written as `label:`. Unknown raw
commands are compile errors in contracted raw blocks. Raw instructions are an
optimizer barrier for the values they touch; the report records the contract and
marks raw cells as byte-readable constants.

The raw parser accepts the full `00`..`FF` opcode range as two-digit hex. It
also accepts documented command names and the common Anvarov command-reference
notation:

```mkpro
code {
  F π
  F√
  F x^{2}
  F x^{y}
  F↻
  ←→
  К°→′
  К°→′"
  К°←′"
  К∣x∣
  К∧
  К∨
  К⊕
}
```

ASCII spellings are equivalent where they are clearer in source control:
`F pi`, `F sqrt`, `F x^2`, `F x^y`, `F reverse`, `<->`, `К °->′`,
`К °<-′"`, `К |x|`, `К *`, and `К /`. Comparison aliases are normalized too:
`F x!=0` may be written as `F x≠0`, and `F x>=0` as `F x≥0`.

Branch raw commands take a following label or two-digit address:

```mkpro
code {
  F x≠0 retry
  БП done
retry:
  К БП 7
done:
  С/П
}
```

Memory commands accept canonical and compact forms. `X->П 3`, `X→П R3`, and
`хП3` are the same direct store; `П->X 3`, `П→X R3`, and `Пх3` are the same
recall. Indirect forms use the blue prefix, for example `К БП 7`, `К x≥0 e`,
`К X→П R4`, or compact `КБП7`, `КхП4`, `КПх4`.
`feature mk61` is the default machine profile and may be omitted. Symbolic
direct raw access to `Rf` is accepted only when the source declares `feature
mk61s-mini-expand` (or when the same profile is forced with `mkpro-native
compile --feature mk61s-mini-expand`). Raw hex bytes such as `4F`
and `6F` remain explicit low-level opcodes. Indirect forms such as `К БП f` and
`К П->X f` remain invalid; the `*F` indirect raw bytes are stock R0 aliases.

For undocumented aliases and not-normally-entered commands, use the hex opcode
directly: `1F`, `2F`, `3D`, `3E`, `4F`, `5F`, `6F`, `7F`..`EF`, and
`F0`..`FF`. See `docs/03-command-reference.md` for the command catalog and
machine notes.

When a manual listing contains a supported not-normally-entered `F*` byte,
the report can include a `# Patch Listing`. Type the main listing with the
shown `К НОП` placeholder, then press the patch keys to overwrite that address
with the final byte. `--out keys` derives the same patch sequence even when the
compiled delivery mode is `hex`, because key output is inherently a manual
procedure.

## Event Dispatch

Use `match` when a tile or event code selects one of several actions. Each
constant numeric value may appear only once. With `const N = 3`, the cases `1..N`
and `3..5` overlap. Repeating a value within a single case, as in
`N, 2 + 1`, is also an error. The diagnostic identifies both the duplicate
and the first occurrence. A range includes both endpoints and matches integers only. The compiler
checks the bounds directly, so `0..255` needs no splitting. A fractional
label such as `5.5` can appear alongside `0..255`.

The program evaluates the expression after `match` once and remembers its
value. It checks cases from top to bottom and labels within each case from
left to right. The first match selects the action. All remaining labels
and their calls are skipped. If no label matches, `otherwise` runs when present.

A range label tests for an integer even when its endpoints are adjacent.
For example, `0.99999999` skips `0..1` and matches a subsequent label
`0.99999999`. The two labels `1` and `0.99999999` select different branches
in either order. The range `0..99999999` includes `99999999` and excludes `1E8`.

Naming a label preserves its precision. With `const K = 0.99999999`,
`1` skips the `K => ...` arm and `0.99999999` selects it.

Numeric labels compare against the original value without a tolerance.
When `x = 0`, consecutive labels `1E-13` and `1` both miss. The same holds
for `-1E8` followed by `1`. Duplicate checks use the value of a constant.
For example, with `const K = sqrt(4)`, `K` and `2` are duplicate labels.

Labels can be expressions. As in a formula, `!`, `&&`, `||` and `in` yield
`0` or `1`. The program compares that number with the saved value.
Here `match` remembers zero. The first `tick()` increments `n` to one
and returns one, which misses. Then `!n` yields zero, so the second case
matches and skips the next `tick()`. The display reads `1`.

```mkpro
program Labels {
  state { n: packed = 0 }
  fn tick() {
    n++
    return n
  }
  match n {
    tick() => halt(9)
    !n, tick() => halt(n)
    otherwise => halt(8)
  }
}
```

```mkpro
match tile {
  0 => cave()
  3 => event_3(tile)
}

fn event_3(question) {
  memory_code = question
  warning()
  memory()
  answer = read()
  if answer == memory_code {
    strength++
    score++
    plans -= pos
  }
  else {
    strength -= 3
  }
}
```

The author writes ordinary control flow. The compiler still chooses dispatch
layout, inlining, tail sharing, and branch removal.

## Optimizer Contract

The machine model is `mk61`. The compiler always runs the maximum optimizer and
automatically considers stack scheduling, indirect flow,
`FL0`..`FL3`, arithmetic branch removal, tail merging, `В/О` as one-cell
`БП 01`, code/data overlay, address constants, dark entries, R0/T aliases,
X2/display-byte packing, hex/sign mantissa forms, `F0`..`FF` no-ops, and
error-stop idioms.
Opcode `5F` is modeled separately from filler no-ops: in `mk61` it is a
raw display-state transform, not a hang and not a generic filler.

The optimizer is automatic. Source code never says "use dark entry" or "use
X2"; the compiler either proves the precondition and applies the shorter
lowering, or records the shorter candidate as rejected with the missing proof or
layout fact.

The source only states what is allowed semantically. The report explains:

- machine features actually used,
- static proofs and assumptions,
- emulator facts from the MK-61 model,
- rejected shorter candidates,
- external budget and hot blocks.

Unsupported high-level effects fail compilation instead of becoming comments.
There is no production spatial template path: spatial programs must lower from
their actual AST nodes through ordinary IR. Board/cell queries lower into
the same expression and control-flow IR as the rest of the language.

`reference` is report metadata only and must not change code generation. For
known catalog references, the report resolves the manifest path, counts the
real addressed span (`max(address)+1`), occupied entries, and gaps, and keeps
`referenceSteps` equal to that span for existing report consumers. Missing
listings fall back to the budget with a warning.

For compiled programs the report marks selected tactics, not source switches:
indirect register flow, code/data overlay, X2/`ВП`, display-byte packing, and
raw machine facts appear only when a real IR lowering or optimizer pass selected
them. Super-dark dispatch and cyclic/dark layout stay as rejected candidates
unless the layout verifier proves both halves: FA..FF entry/continuation cells
and a dispatch register containing a proved FA..FF selector.
Numeric dispatch lowering normally reorders cases for the cheapest residual
compare chain, but the compiler also tries a size-rescue source-order variant;
allocator decisions for ephemeral input and dispatch scratch are made against
the same chosen ordering mode as lowering, so speculative layout candidates do
not lose required selector storage.

`packed-bcd-popcount-fold` is a generic, proof-gated source rewrite. It replaces
a counted per-digit popcount loop with three parallel BCD bit planes and a
base-100 horizontal reduction only when the source is explicitly masked to
digits `0..7`, the loop shape is exact, decimal spill and mantissa bounds are
proved, and the discarded scratch results have no reads outside the fold. It
does not depend on program, function, state, or register names and does not use
dark-side placement.

Documented capabilities such as `branch-removal`, `arithmetic-if-*`,
`zero-condition-test`, `dispatch-compare-chain`, and `fl-decrement-branch` are
reported `active` when their literal rewrite fires. This keeps the capability
report tied to proof-backed optimizer behavior rather than to template paths.

## Current Generic Source Nodes

The parser keeps these high-level statements as typed source nodes:

An expression may continue on following physical lines while `(` or `[` is
open, or after an unfinished operator such as `+`, `*`, `=`, or `,`. The whole
expression remains one source statement and keeps the line number of its first
physical line.

- `pause(...)`
- `preview(...)`, `preview(frame(...))`
- `name = read()`
- `halt()` or `halt(...)` with a list of fields
- `name = expr`
- `name = predicate` stores `1` or `0`
- `name += expr`, `name -= expr`, `name *= expr`, `name /= expr`
- `name %= expr` takes the remainder. `name ^= expr` and `name **= expr` raise a value to a power.
- `name++` and `name--` add and subtract one. All these operations accept
  an indexed target, such as `slots[i]++` or `slots[i] %= 10`.
  In `slots[next()]++` the compiler evaluates `next()` once.
- `if predicate { ... }`, `unless predicate { ... }`,
  `if predicate { ... } else { ... }`, and
  `if predicate { ... } else if predicate { ... } else { ... }`.
  `else` may be written either on its own line after `}` or as `} else {`.
  The `unless` branch runs when the entire condition is false. See
  [Logical Conditions](#logical-conditions) for `!`, `&&`, `||`, precedence,
  and short-circuit evaluation.
- `while predicate { ... }`
- `loop { ... }`
- `for i in first..last { ... }`, `for i in first..last step -1 { ... }`
- `break` and `continue` inside [loops](#loops-and-loop-control)
- `fn_name(arg1, arg2)`
- `match expr { values => action }` accepts at most one `otherwise` branch.
  Case values are comma-separated and may
  include inclusive integer ranges: `1..3 => action` is the same as
  `1, 2, 3 => action`. A case action is either a single inline statement or a
  braced block:

```mkpro
match key {
  1..3 => {
    score += 10
    lives -= 1
  }
  4 => score += 1
  otherwise => lives -= 1
}
```

  A `match` range lists integers. For `key: counter 0..99`, two bounds checks
  suffice for `1..9`. For a `packed` field the compiler also checks
  `key % 1 == 0`, so `1.5` skips the case without testing all nine values.
  The program evaluates the selector expression once.

  Combine ranges that share an action in one case. For example,
  `1..9, 11..15 => halt(1)` tests the outer bounds and excludes 10.
  A `packed` selector needs only one fractional check for the entire case.
  The same code handles `match key` and `match (key)`. With numeric labels,
  `match key + 1`, `match slots[i]` and `match next()` share the range checks
  and evaluate the selector once, even when the first test fails.

  Blocks stay in the enclosing function's scope, so `return` inside a block
  case returns from the surrounding `fn`. Single-action cases and helper
  functions (`1 => big_win()`) keep working unchanged and lower the same way.
- query expressions: `line_count(set, cell)`, `neighbor_count(set, cell)`,
  and `cell_at(board, pos)`
- formula helpers: `abs`, `acos`, `asin`, `atg`, `bit_and`, `bit_clear`,
  `bit_has`, `bit_mask`, `bit_not`, `bit_or`, `bit_set`, `bit_toggle`, `bit_xor`,
  `cell_at`, `cell_clear`, `cell_has`, `cell_mask`, `cell_set`, `cell_toggle`,
  `cos`, `digit_add`, `digit_at`, `digit_set`, `entered`, `eq_any`, `exp`,
  `frac`, `from_min`, `from_sec`, `inv`, `int`, `lg`, `ln`, `line_count`, `max`,
  `grid_norm`, `grid_wrap`, `neighbor_count`, `near_any`, `packed_add`,
  `packed_digit`, `packed_score`, `pi`, `pow`, `pow10`, `random`, `sign`,
  `sin`, `sqr`, `sqrt`, `sum`, `tg`,
  `to_min`, `to_sec`.
- contracted `raw { ... }` blocks for explicit MK-61 command sequences

Assignments, updates, comparison predicates, function parameters, loops, and
function calls lower through the generic compiler path. Query expressions are captured as
spatial query nodes before code generation. A `loop` is a real loop, and `fn` blocks
compile as `ПП`/`В/О` procedures, direct terminal jumps, or inline code depending
on the compiler's cost model and termination analysis. Calls must pass exactly
the parameters declared by the function.

```mkpro
fn jump_to(floor) {
  current_floor = floor
  strength -= floor
}

fn jump_floor() {
  match current_floor {
    1 => jump_to(2)
    2 => jump_to(3)
    3 => jump_to(1)
  }
}
```

When all calls to a small parameterized function use literal values and duplicating
the body is cheaper than storing the parameter and calling a shared subroutine,
the lowerer specializes those calls automatically.

Statement-level actions use the same call shape as the rest of the language:
write `apply_step(player + 1)`, because `apply_step` is a function call and
`player + 1` is an expression. Syntax words and built-in names such as `pause`,
`read`, and `halt` cannot be used as function names.
The parser reserves `board`, `break`, `continue`, `else`, `expected_mode`,
`expected_mode_only`, `fn`, `for`, `halt`, `if`, `loop`, `match`, `otherwise`,
`pause`, `preview`, `program`, `read`, `return`, and `state` as function names.

Current scalar lowerings are still deliberately small and auditable:

- `coord` is represented as a packed numeric value; `pos.floor` usually lowers
  to `int(pos / 100)`, with `100` automatically placed in setup state when that
  is cheaper than entering three digits. For `packed_decimal_zero_run` cave
  coordinates, the floor is the integer part, so `pos.floor` lowers to
  `int(pos)`.
- `random()` is `[0, 1)` via `К СЧ`; `1` never appears, and `0` only in rare
  hexadecimal-`Y` stack cases.
- `random(a..b)` draws an integer including both endpoints. The compiler
  evaluates `int(random(b - a + 1)) + a` and uses `x - frac(x)` for the
  integer part to keep the MK-61 generator advancing.
- `random(max)` and `random(min, max)` scale a fraction and exclude the upper
  bound. `random(domain)` draws a coordinate from a board domain.
- `cells(domain) = random()` is moved to reported setup state by the optimizer.
- cell-set membership is written as `item in collection`; the lowering keeps the
  compact comparison form internally when that is smaller.
- rewards are ordinary updates such as `treasure += expr`.

## Optimization Reference

This language reference intentionally stops at the optimizer contract. The
concrete rewrite catalogue, capability IDs, proof model, and fixed-point IR pass
order are maintained in
[MK-Pro Optimization and Lowering Strategy Reference](20-mkpro-optimization-reference.md).

For source authors, the practical rules are:

- Write semantic MK-Pro constructs (`pause`, `read`, `fn`, `match`, `loop`,
  state updates, and `raw`) rather than machine-placement hints.
- The compiler may fuse prompts, inline or share functions, reorder dispatch
  layout, reuse stack/register state, activate X2/display-byte forms, and
  select indirect or layout-sensitive machine tactics when the reportable
  proofs exist.
- `mk-pro explain` and `mk-pro --out json` are the source of truth for which
  optimizations fired, which machine features were used, and why shorter
  candidates were rejected.

The language contract is that these transformations preserve observable MK-61
behavior under the selected exact-machine model. Unsupported high-level effects
still fail compilation instead of becoming comments or implicit machine
templates.
