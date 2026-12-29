# MK-Pro examples

All 36 top-level examples fit the 105-cell stock MK-61 window using their
documented input contracts. [Lazarev's submarine](podvodnaya-lodka-lazarev.mkpro)
uses all 105 cells. Its 84-cell installer runs first and is then replaced
by the main listing.

## Random integers

[Jack Pot](jack-pot.mkpro) draws a digit with `random(0..9)` and
[Sea Battle](sea-battle.mkpro) chooses the next shot with `random(ocean)`.
Both endpoints count. On `board ocean(0..9, 0..9)` every number from 0 to
99 is a valid coordinate. On a smaller board the draw skips unused columns.
[Labyrinth777](labyrinth777.mkpro) uses two independent
calls to `random(1..SIDE)` in its setup program, one for each coordinate.
The same `SIDE = 7` sets the bounds for all three coordinates and limits
each move. It costs no extra steps.

In the next example the draw goes through a function and a variable.
The compiler still protects the generator from the MK-61 `К [x]` bug.
From a cold start the first five rolls are 4, 6, 9, 1 and 8.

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

Try `loop { pause(int(random(1..9))) }` in place of the loop above. The
integer draw needs no second truncation. The first seven rolls are
4, 6, 9, 1, 8, 9 and 4.

Try replacing the display in the loop below with `pause(min(n, 5))`.
After a reset the first eight outputs are 4, 5, 5, 1, 5, 5, 4 and 5.
For `pause(abs(n - 5))` they are 1, 1, 4, 4, 3, 4, 1 and 1.
Check the entire sequence. A correct first roll can hide a stuck generator.

To check parity, run the following loop from a cold start. The first eight
screens read 0, 0, 1, 1, 0, 1, 0 and 0. Change the divisor to 10 to see
the original rolls 4, 6, 9, 1, 8, 9, 4 and 6. To display 1 for an even
roll, use `pause(n % 2 == 0)`. Its first eight results are 1, 1, 0, 0,
1, 0, 1 and 1.

```mkpro
program RollParity {
  state { n: packed }
  loop {
    n = random(1..9)
    pause(n % 2)
  }
}
```

Restart the program for each replacement of the `pause` line.

| Expression | First eight displays |
|---|---|
| `(n ^ 1) % 2` | 0, 0, 1, 1, 0, 1, 0, 0 |
| `n % 2 != 1` | 1, 1, 0, 0, 1, 0, 1, 1 |
| `grid_norm(n, 2)` | 2, 2, 1, 1, 2, 1, 2, 2 |
| `int(n / 2)` | 2, 3, 4, 0, 4, 4, 2, 3 |

Use `!(n % 2)` for the same even-roll test. The forms `int(0.5 * n)`
and `int(n * 0.5)` give the same halves as `int(n / 2)`. Restart before
each experiment so that every sequence starts from the same state.

This version keeps the roll in the second bank slot. From reset it shows
4, 6, 9, 1, 8, 9, 4 and 6. Removing `int` leaves all eight rolls unchanged.

```mkpro
program SlotRoll {
  state {
    a: packed[1..2]
    i: counter 1..2 = 2
  }
  loop {
    a[i] = random(1..9)
    pause(int(a[i]))
  }
}
```

To check the whole sequence, replace the loop body with
`pause(abs(-random(1..9)))` or `pause(min(random(1..9), 9))`.
Restart before each run. Each version consumes one draw per turn.

The series of halves also survives a function call and a copy. From reset this
program displays `2, 3, 4, 0, 4, 4, 2, 3`. Replace `int(n / 2)` with
`abs(-n)` to see the rolls themselves.

```mkpro
program RollHalf {
  state {
    a: packed
    n: packed
  }
  fn roll() { return random(1..9) }
  loop {
    a = roll()
    n = a
    pause(int(n / 2))
  }
}
```

To see which roll produced each parity, copy the draw and pause twice.
From a cold start the first four pairs are `0, 4`, `0, 6`, `1, 9` and
`1, 1`. Replacing `n % 2` with `n % 2 > 0` gives the same pairs. The
second pause can affect later rolls because the MK-61 generator uses Y.

```mkpro
program ParityCopy {
  state {
    a: packed
    n: packed
  }
  loop {
    a = random(1..9)
    n = a
    pause(n % 2)
    pause(n)
  }
}
```

This single-value range still advances the generator. The whole program
fits in three cells, `3B 08 50`, and the display reads 8.

```mkpro
program FixedRoll {
  halt(9 - (3 == random(3..3)))
}
```

[Rambo III](rambo-iii.mkpro) feeds each full draw back into Y with
`random_state = random(0, 1, random_state)`, following steps 92–95 of
the original listing.

Reusing the variable for input ends the dependency on the draw. Try
entering `2.7` when this program pauses. It displays `2`. The four
instructions in the main listing are `К СЧ`, `С/П`, `К [x]` and `С/П`.

```mkpro
program DrawAndRead {
  state { x: packed }
  x = random()
  pause(x)
  x = read()
  halt(int(x))
}
```

### Rounding a roll up

After reset the first five rolls are 4, 6, 9, 1, 8. This loop displays
2, 3, 5, 1, 4. Try replacing the expression with `int((n + 1) / 2)`.
Each iteration still consumes one roll. Check several turns because
an extra fractional part instruction can affect the *next* roll.

```mkpro
program RoundRoll {
  state {
    n: packed
    k: packed = 2
  }
  loop {
    n = random(1..9)
    pause(int((1 + n) / k))
  }
}
```

### Testing a roll once

Run each variant from a cold start. The first five rolls are 4, 6, 9,
1 and 8. The comparison below displays 0, 1, 1, 0 and 1. Replacing the
comparison with `n % k` gives 0, 2, 1, 1 and 0.

```mkpro
program Threshold {
  state {
    n: packed
    k: packed = 4
  }
  loop {
    n = random(1..9)
    pause(n - 4 > 0)
  }
}
```

Keeping `k` unchanged gives the following results on the same rolls.
Start each run with a reset calculator.

| Expression inside `pause` | First five screens |
| --- | --- |
| `min(n, k)` | 4, 4, 4, 1, 4 |
| `max(n, k)` | 4, 6, 9, 4, 8 |
| `int(n / k)` | 1, 1, 2, 0, 2 |
| `(n - 1) % 2` | 1, 1, 0, 0, 1 |

## Array indices

The following program displays 74. Writing to the scalar `slots_1`
leaves the first array element intact. Replacing `slots[1]` with
`slots[3 / 2]` gives a compile error. For a variable index, check the
bounds and the fractional part before accessing the array. Both
`halt(slots)` and `slots = 9` need an index. An initializer list must
supply each item, so `[4,,6]` is an error. A single number fills every slot.
[Guess the digit](zagaday-tsifru.mkpro) initializes all three weights with
`weights: packed[1..3] = 0`.

```mkpro
program Slots {
  state {
    slots: packed[1..3] = [4, 5, 6]
    slots_1: packed = 7
  }
  halt(10 * slots_1 + slots[1])
}
```

### Two addresses in one array

Enter 0 to copy the second slot into the first and see 77. Enter 1
on a fresh run to copy in the other direction and see 44.

```mkpro
program MirrorSlots {
  state {
    i: counter 0..1
    a: packed[0..1] = [4, 7]
  }
  i = read()
  a[i] = a[1 - i]
  halt(10 * a[0] + a[1])
}
```

A call between two reads can change the address. With input 0 the
next program computes `4 + 1 + 7`. With input 1 it computes `7 + 0 + 4`.

```mkpro
program FlipSlots {
  state {
    i: counter 0..1
    a: packed[0..1] = [4, 7]
  }
  fn flip() {
    i = 1 - i
    return i
  }
  i = read()
  halt(a[i] + flip() + a[i])
}
```

### Reading a second slot during an update

The installer draws once and puts the result of the comparison in `i`.
With `i = 1` the update adds 5 to 4. The first two screens show 9 and 5.
The last screen shows 27, the result of changing the units digit of 23.

```mkpro
program NeighborSlots {
  state {
    a: packed[1..3] = [4, 5, 23]
    i: packed = random(3..3) > 0
  }
  a[i] += a[i + 1]
  pause(a[1])
  pause(a[2])
  halt(digit_set(a[i + 2], 1, 7))
}
```

A function on the right can change a different slot. The next program
displays 2 and then 7. Try replacing `a[i] = touch()` with
`halt(read() ^ a[1])` and removing both output lines. With the original
exponent 3, entering −2 gives −8.

```mkpro
program TwoWrites {
  state {
    a: packed[1..2] = [3, 4]
    i: packed = 1
  }
  fn touch() {
    a[2] = 7
    return 2
  }
  a[i] = touch()
  pause(a[1])
  halt(a[2])
}
```

Now replace `a[i] = touch()` with `a[i] += a[i] + i`. The two reads
of `a[i]` both give 3, so the screens show 7 and 4. In a separate run
with the array unchanged, try `halt(read() ^ a[1 + 0])` as the only
statement after the declarations. Entering −2 still gives −8.

## Arithmetic and comparisons

- The victory code in [Rambo III](rambo-iii.mkpro) is `8.1020088E14`.
  The installer enters `81020088 ВП 7` to fit the eight-digit mantissa.
  At the other end of the scale, `halt(1.2 / 1E10)` displays `1.2E-10`.

- [Functions Demo](functions-demo.mkpro) defines its own `sqr(n)` using `n ^ 2`.
  The equivalent spellings `n * n`, `n ** 2` and `pow(n, 2)` use the same
  calculator instruction. The whole program occupies 11 cells.
  In `sqr(x) + sqr(y)` both calls can inline the square directly in X.
  Try inputs 3 and 4 for a result of 25. Changing the body of `sqr` to
  `return 7` gives 14 for the same inputs. With the original `sqr`,
  adding `x++` at the start of
  `sum_of_squares(x, y)` would give 32 and leave the input field `x`
  unchanged. The example compiles with
  `--strict`, which reports the line of `halt(reslut)` and suggests `result`.
- [Jack Pot](jack-pot.mkpro) tests whether the sum of three digits is divisible
  by five with `(digits[2] + digits[3] + digits[4]) % 5 == 0`.
- [Nekromant](nekromant.mkpro) keeps the last three digits
  with `left %= 1000` after extracting the leading digit.
- [Treasure Cave](cave-treasure.mkpro) decrements the first resource with
  `resources[1]--`.
- [Guess the digit](zagaday-tsifru.mkpro) uses `score += (player != prediction) * 8 - 7`,
  scoring +1 for a miss and −7 for a correct prediction. Training extracts
  each bit with `int(player / place) % 2` for `place` equal to 1, 2 and 4.
  On a fresh start in radians, entering 1 three times gives scores 1, 2 and −5.
- [Labyrinth777](labyrinth777.mkpro) keeps the player inside the maze with
  `min(max(room + delta, 1), SIDE)`. The compiler uses the original five-operation
  correction because the move changes an integer coordinate by at most one.
- [4x4 tic-tac-toe](tic-tac-toe-4x4.mkpro) uses `max0(score, best_score)` to
  preserve the MK-61 rule that zero wins. Both `max0` and `min0` return zero
  if either input is zero.

### The last decimal digit

Enter `0.99999999`. The two screens show `1.9999999` and `2`.
On the MK-61 the choice of operation affects the last digit and
can even change the integer part.

```mkpro
program LastDigit {
  state { x: packed }
  x = read()
  pause(x / 0.5)
  halt(x * 2)
}
```

For a product near the lower exponent limit, enter `1E-50` twice.
The intermediate product has exponent −100. The two screens show
−1 and 1, including when the product comes from a function.

```mkpro
program ProductSign {
  state {
    x: packed
    y: packed
  }
  fn mul(t) { return t * y }
  x = read()
  y = read()
  pause(sign(-mul(x)))
  halt(sign(mul(x) / mul(x)))
}
```

### Compact arithmetic

Enter 5 and 2. The result is 9. Try replacing the expression inside
`halt` with `(i - j) ^ 2`. Both versions take eight cells including the
two input stops and the final display.

```mkpro
program SquareDifference {
  state {
    i: counter 1..9
    j: counter 1..9
  }
  i = read()
  j = read()
  halt(i ^ 2 + j ^ 2 - 2 * i * j)
}
```

For the last three rows remove the declaration and input of `j`.

| Expression inside `halt` | Result for these inputs | Cells |
|---|---:|---:|
| `min(i, j) == max(i, j)` | 0 | 12 |
| `i % 4 % 2` | 1 | 10 |
| `digit_at(digit_set(12, 1, i), 1)` | 5 | 2 |
| `eq_any(i, 3, 4, 5, 6, 7) == 0` | 1 | 13 |

### Initial values and rollover

The installer draws one ticket number and reads its last digit from the
second slot. The counter crosses its upper bound. The first two screens
show 1 and 9. The next two show 0, first as a remainder and then as the
new counter value. The final screen shows the last digit plus 24.

```mkpro
program Rollover {
  state {
    tickets: packed[1..3] = [100, random(100..999), 999]
    digit: counter 0..9 = digit_at(tickets[2], 1)
    i: counter 0..9 = 9
  }
  i++
  pause(i > 9)
  pause(min(i, 9))
  pause(i % 10)
  i %= 10
  pause(i)
  halt(sum(digit, 12, 12))
}
```

### A draw in a macro and a keyboard comparison

The installer draws once. Enter 5 to see 7 twice, or enter 3 to see 0.
Try `if read() < read()` instead, entering 3 and then 5.

```mkpro
program DrawAndCompare {
  state { digit: packed = digit_at(random(27..27), 1) }
  if read() > 3 {
    pause(digit)
    halt(digit)
  }
  halt(0)
}
```

### Two digits from the keyboard

Enter 3 and 2. The result is 5. Try replacing the final expression with
`digit_set(i, 1, j)` to see 2. This changes the size from six cells to
three. Try `digit_set(i * 10 + j, 2, j)` to see 22 in five cells or
`max(i, j) * min(i, j)` to see 6 in six cells. All four versions stop
twice for input.

```mkpro
program TwoDigits {
  state {
    i: counter 1..9
    j: counter 0..9
  }
  i = read()
  j = read()
  halt(max(i, j) + min(i, j))
}
```

Change `j` to `counter 1..9` and try these final expressions. The counts
include both keyboard stops and the result. Enter 5 followed by 2.

| Expression inside `halt` | Display | Cells |
|---|---:|---:|
| `max(i, j) - min(i, j)` | 3 | 8 |
| `digit_set(digit_set(12, 1, i), 1, j)` | 12 | 5 |
| `eq_any(i, 1, 2, 3) == 0` | 0 | 12 |
| `i > j \|\| i < j` | 1 | 9 |
| `min(i, max(i, j))` | 5 | 5 |
| `digit_set(10*i + j, 1, digit_at(10*i + j, 1))` | 52 | 8 |

For a single `i: counter 1..9`, keep only `i = read()` and enter 5.
Both `halt(grid_norm(i + 9, 9))` and `halt(int(i / 2) * 2 + i % 2)`
produce 5 in two cells including the input. The test
`halt(near_any(i, 1, 4, 5, 6) >= 0)` accepts 3 through 7 in 13 cells.

### Exact arithmetic after assignment

The two screens show the same number. The intermediate values are small
integers, so the compiler can drop both subtractions and combine the offsets.

```mkpro
program Offsets {
  state { i: counter 0..9 = 0 }
  i = random(1..9)
  pause(10 - (10 - i) + 24)
  halt(sum(i, 12, 12))
}
```

### Reading inside the first label

Enter 1 at the 7 prompt to select the first arm. The label evaluates
to 2 and the next screen shows 3. Entering 2 selects the fallback
and displays 4. The selector keeps the value it had before the read.

```mkpro
program PromptLabel {
  state { x: packed = 2 }
  pause(7)
  match x + 0 {
    read() + 1 => halt(3)
    otherwise => halt(4)
  }
}
```

### Reading through two functions

Enter 3 at the first 7. The next screen shows 5. Continue to the second
7 and press `С/П` without entering a number. The assignment separates
the second prompt from the read, so wait for the next stop to enter 3.
The last screen shows 5 again.

```mkpro
program AnswerChain {
  state { x: packed }
  fn ask() { return read() }
  fn plus(t) { return ask() + t }
  pause(7)
  pause(plus(2))
  pause(7)
  x = 2
  halt(plus(x))
}
```

### A decimal field and a literal zero

Both `packed` fields represent ordinary digits here. The first screen
shows `1,2` and the second shows `1,1`. The last screen keeps the zero
in `L,0` because it belongs to the label.

```mkpro
program DecimalFields {
  state {
    a: packed = 1
    b: packed = 2
  }
  pause(a, ".", b + 0)
  pause(a, ".", a)
  halt("L.0")
}
```

### Widths through a function and an array

The result of the two calls ranges from 2 to 11. It occupies two places
beside the leading 1, so the first screen reads `111`. The array element
keeps both digits after the decimal point. The final screen reads `1,02`.

```mkpro
program Widths {
  state {
    n: counter 0..9 = 9
    a: counter[1..2] 0..99 = [2, 3]
  }
  fn inc(t) { return t + 1 }
  pause(1, inc(inc(n)))
  halt(1, ".", a[1] + 0)
}
```

### Checking a mask after a choice

Enter 1 to set a bit in the first mask or 0 to use the second mask.
At 7, press `С/П`. The final screen shows 0 for the first choice and
1 for the second. Both branches leave a mask in `x`.

```mkpro
program MaskChoice {
  state { x: packed = 0 }
  if read() {
    x = bit_set(8.02, 7)
  } else {
    x = bit_mask(0)
  }
  pause(7)
  halt(x == sum(8, 0.1))
}
```

### A zero on the display

Enter `1E-50` using `ВП`. The first result looks like zero. Continue with
`С/П` to see `1E-50` again. The second expression recomputes the square
from the original input and scales it before the tiny result leaves X.
Storing the square in `x` before the pause would lose it on recall.

```mkpro
program SmallWord {
  state { x: packed }
  x = read()
  pause(x ^ 2)
  halt((x ^ 2) * 1E50)
}
```

### Precision at a power of ten

Both screens show 1. The calculator rounds `10 - x` to `1E-6` and
`x - 10` to zero, so changing both comparisons to `x < 10` gives two zeros.

```mkpro
program Precision {
  state { x: packed = 9.9999995 }
  pause(10 > x)
  if 10 > x { halt(1) }
  halt(0)
}
```

To see how selecting a value differs from testing a rounded difference,
use `pause(max(x, y))` and `halt(min(x, y))` with `y: packed = 10` in
the same state block. The two screens show 10 and 9.9999995.

### A computed label at the rounding boundary

Enter 9.9999995 and 10. The first screen shows 1 because the subtraction
used by `==` rounds to zero. The second shows 2 because `match` checks
the actual values. Use 10 for both inputs to get 1 on both screens.

```mkpro
program ExactLabel {
  state {
    value: packed
    label: packed
  }
  value = read()
  label = read()
  pause(value == label)
  match value {
    label => halt(1)
    otherwise => halt(2)
  }
}
```

### Keeping both marks

Enter 1 and 2. The line contains two different marks. Enter 2 twice
on a fresh run and the count stays at one. Replace `line_count` with
`neighbor_count` for the counts 1 and 0 respectively.

```mkpro
program TwoMarks {
  board row(1..4, 0..0)
  state {
    marks: cells(row) = 0
    first: coord(row)
    second: coord(row)
  }
  first = read()
  second = read()
  marks += first
  marks += second
  halt(line_count(marks, second))
}
```

### A corner and its neighbors

Enter 0 to count neighbors of the only marked cell. The result is 0.
Enter 11 on a fresh run to count the marked cell across the diagonal.
The result is 1.

```mkpro
program Corner {
  board field(0..1, 0..1)
  state {
    marks: cells(field) = 0
    probe: coord(field)
  }
  marks += 0
  probe = read()
  halt(neighbor_count(marks, probe))
}
```

On a board numbered from 1, both of these queries find the single mark
at 11. The first query draws the coordinate once. The second looks along
the lines through 12. Run each version separately to fit the stock MK-61.

```mkpro
program OneMark {
  board f(1..2, 1..2)
  state { m: cells(f) = 0 }
  m += 11
  halt(neighbor_count(m, random(12..12)))
  // Replace the previous line with halt(line_count(m, 12)).
}
```

### Moving the board origin

The first run below returns 2. Move the board to `1..2, 1..2` and replace
54 and 55 with 11 and 12 throughout. The result stays the same.

```mkpro
program Row {
  board f(4..5, 5..6)
  state { m: cells(f) = 0 }
  m += 54
  m += 55
  halt(line_count(m, 54))
}
```

For a single column, try `board f(0..0, 0..6)` with only `m += 6` and
`halt(line_count(m, 0))`. The result is 1.

On the following board the nine possible squares are 0, 1, 2, 10, 11,
12, 20, 21 and 22. Press `С/П` for the next square.

```mkpro
program RandomSquare {
  board field(0..2, 0..2)
  loop { pause(random(field)) }
}
```

### Negation in arithmetic

[Teleport](teleport.mkpro) uses `if !command` to recognize zero. The same
operator can give a numeric bonus for a turn without a miss. This program
displays `8`, then `1`, then `0`. The parentheses on the last line extend
negation to the entire sum.

```mkpro
program Bonus {
  state {
    score: packed = 7
    miss: flag = 0
  }
  pause(score + !miss)
  pause(!score + 1)
  halt(!(score + 1))
}
```

### A fixed exponent in an array

Enter `-2` at the input stop. The index is fixed at 1, so the compiler
can use a cube even with a negative base. Updating the other slot
leaves the exponent equal to 3. The result is `-8`. Try replacing
`powers[i]` with `((powers[1] == 3) + 2)` for the same result.

```mkpro
program FixedPower {
  state {
    powers: packed[1..2] = [3, 2]
    i: counter 1..2 = 1
  }
  powers[2] = 1
  halt(read() ^ powers[i])
}
```

### Reusing an operand

This program pauses at `4`, then `0`, then `1`. The two sides of each
comparison can use the same variable. The final screen reads `16`.
The compiler computes the fourth power with two squares, which also
work for negative bases.

```mkpro
program Arithmetic {
  state {
    n: packed = 6
    base: packed = -2
    serial: packed = 99999999
  }
  pause(n - n / 3)
  pause(n == n + 1)
  pause(serial % 2)
  halt(base ^ 4)
}
```

Keep `%` for large numbers. The MK-61 has eight mantissa digits, so
`frac(serial / 2)` loses the half in this example. For a small counter
the compiler can safely use that shorter test. [Jack Pot](jack-pot.mkpro)
only needs to test sums from 0 through 27.

Both arguments can use the same value. The pause shows `6` and the final
screen shows `3`. Entering `6` through `a = read()` works the same way.

```mkpro
program Limits {
  state { a: packed = 6 }
  pause(max(a, a - 1))
  halt(min(a, a / 2))
}
```

With `a: counter 0..99`, the compiler can replace `min(a, 99)` and
`max(a, 0)` with `a`. It also knows that `a <= 99` is true. Use `packed`
for unrestricted input and clamp it before assigning it to a counter.

For the same counter, `a % 1` is zero. Both `min(a, a)` and `max(a, a)`
read `a` once. When `a` stays in range, `min(a + 1, 100)` costs as much
as `a + 1`. The [clock](clock.mkpro) illustrates a different case. After
`minute++` the value can reach 60, so the rollover test must stay.

The calculator evaluates `1 / 3` with its reciprocal instruction.
The first screen shows zero and the second shows one. Both divisions
produce the same eight-digit mantissa.

```mkpro
program Third {
  const THIRD = 1 / 3
  state { a: packed = 1 }
  pause(a / 3 - THIRD)
  halt(a / 3 == THIRD)
}
```

The following program shows `1`, `1`, `0`, `3` and `1`. The first two
expressions subtract the large numbers before adding `a`. In `K` the
calculator loses the unit at the first addition. Both the index and
the exponent use the resulting zero.

```mkpro
program Rounding {
  const K = 1 + 1E12 - 1E12
  state {
    a: packed = 1
    b: packed = 1E12
    c: packed = 1E12
    bank: packed[0..1] = [3, 7]
  }
  pause(a + (b - c))
  pause(a - -(b - c))
  pause(K)
  pause(bank[K])
  halt(3 ^ K)
}
```

### Bounds after a match

Enter two integers from 1 through 5. Try 5 and 1 for a result of 2,
then 5 and 4 for a result of 5.

```mkpro
program BoundedScore {
  state {
    x: counter 1..5
    y: counter 1..5
    r: packed = 4
  }
  fn f(t) { return t * x }
  x = read()
  y = read()
  r = max(5, r)
  match y {
    1, 3 => r += y + 2
    otherwise => r += x
  }
  r += f(frac(f(x) / 2))
  halt(min(min(r, x), sum(y, y)))
}
```

Every update keeps `r` at least 5. Since `x` is at most 5, the inner
minimum is always `x`. Both inputs are still needed. The compiler can
produce the same result with `halt(min(x, y + y))` after the two reads.

### An exact value across a pause

Enter 4 and 2. The pause shows `2.25`. Press `С/П` to see 4.
Try 1 and 5 to see `2.25` at both stops. Even though the first label
always matches and `min(x, r)` is 1, the program still asks for `y`.

```mkpro
program ExactScore {
  state {
    x: counter 1..5
    y: counter 1..5
    r: packed = 1
  }
  x = read()
  y = read()
  match 1 {
    1, 3 => r += min(x, r)
    otherwise => r -= y
  }
  r += 0.25
  pause(r)
  halt(max(abs(x), r))
}
```

### Subtracting equal inputs

Enter 3 twice to get 0. Enter 3 and 2 to take the other branch and get 5.

```mkpro
program SubtractInputs {
  state {
    x: packed
    y: packed
  }
  x = read()
  y = read()
  if x == y { x -= y } else { x += y }
  halt(x)
}
```

## Repeated operands and keyboard input

The four screens show `1`, `25`, `0` and `1237`. Here the compiler can
compute each result before the first instruction runs. Change `i` to a
`counter 0..9` and read it from the keyboard to try other positions from
1 through 4. The first expression still reduces to `i`.

```mkpro
program Repeated {
  state { i: packed = 1 }
  pause(10 - (10 - i))
  pause(12 + (12 + i))
  pause(1234 == 1234 - i)
  halt(digit_set(1234, i, 7))
}
```

For addition, see [Basic Sum](basic.mkpro). For subtraction, try the
following program. Enter `9` and `2`, pressing `С/П` after each. You can
press `Сх` before typing the second number. The calculator displays `7`, then `0` at the
next press of `С/П`. To try a single input, replace the subtraction
with `digit_set(1234, read(), 7)` and enter `2` for a result of `1274`.

```mkpro
program Difference {
  state { x: packed = 0 }
  x = read() - read()
  pause(x)
  halt(0)
}
```

The next program returns `7`. Changing `LAST` to `sum(1, -2)` makes the
index `-1` and the compiler rejects the access. In a `match` the labels
`grid_norm(2)` and `digit_at(42, 1)` would both mean `2`.

```mkpro
program Index {
  const LAST = sum(0, 1)
  state { slots: packed[0..1] = [3, 7] }
  halt(slots[LAST])
}
```

### Reading after a branch

Enter 1 to see 42, or 2 to see 43. At either prompt enter 3 and
press `С/П` once. The result is 4. If you remove the `else` branch,
the program needs a separate input stop because one path has no prompt.

```mkpro
program ConditionalPrompt {
  state { x: packed }
  x = read()
  if x == 1 { pause(42) } else { pause(43) }
  halt(read() + 1)
}
```

To keep the original input, replace the last two statements with
`pause(!x)` and `halt(x)`. Input 7 gives 0 and then 7. Alternatively,
use `if x > 0 { x += 2 }` and `halt(x)` to get 9.

### Reading at the caller's pause

Enter 3 when 42 appears. Press `С/П` once to see 4.

```mkpro
program Answer {
  fn next_value() { return read() + 1 }
  pause(42)
  halt(next_value())
}
```

The same function can take input at two different prompts. Enter 3 at 42
and 5 at 43. The function adds one to each answer and the display shows 46.

```mkpro
program TwoAnswers {
  state { a: packed }
  fn answer() { return read() + 1 }
  pause(42)
  a = answer()
  pause(43)
  halt(10 * a + answer())
}
```

### An argument and a keyboard answer

Enter `3` at `7` and press `С/П` once. The result is `5`. Replace
`ask(2)` with `x ^ 2 + read()` or `x * x + read()` and the result is
`7` with the same single answer.

```mkpro
program AddAnswer {
  state { x: packed = 2 }
  fn ask(p) { return read() + p }
  pause(7)
  halt(ask(2))
}
```

### Using the first answer in a function

Enter 3 at 7. The function stores 4 in `y` and returns 5. There is
only one prompt, including when you replace `ask(1)` with `ask(id(1))`.

```mkpro
program AdjustAnswer {
  state { y: packed }
  fn id(t) { return t }
  fn ask(t) {
    y = read() + 1
    return y + t
  }
  pause(7)
  halt(ask(1))
}
```

### When to enter the answer

Enter `3` at `7` and press `С/П` once. The result is `6`. The call
to `inc` inside `ask` leaves the answer intact.

```mkpro
program NestedAnswer {
  state { x: packed = 2 }
  fn inc(t) { return t + 1 }
  fn ask(p) { return read() + inc(p) }
  pause(7)
  halt(ask(x))
}
```

Here the assignment separates the two stops. Press `С/П` without
typing at `7`, then enter `3`. The result is `3` even if the compiler
removes the unused store. Removing the assignment from the source
instead lets you enter `3` directly at `7`.

```mkpro
program SeparateAnswer {
  state { x: packed }
  pause(7)
  x = 2
  halt(read())
}
```

### A flag beside the answer

Enter 3 at the 7. The program adds the flag value 1 and stops at 4.
The call to `id` keeps the same prompt as `!x + read()`.

```mkpro
program FlagAnswer {
  state { x: packed = 0 }
  fn id(t) { return t }
  pause(7)
  halt(id(!x) + read())
}
```

### A prompt in a later argument

Enter 3 at the 7. The result is 13. The flag contributes the tens digit
and the answer supplies the units digit.

```mkpro
program AnswerDigit {
  state { x: packed = 0 }
  fn pair(u, v) { return 10 * u + v }
  pause(7)
  halt(pair(!x, read()))
}
```

### A return after a pause

Press `С/П` at the first 3. Enter 5 at the next stop to see 8.
Here `return t` ends the prompt inside `showval`.

```mkpro
program AfterReturn {
  fn showval(t) {
    pause(t)
    return t
  }
  halt(showval(3) + read())
}
```

### Conditional input after a pause

Enter 3 at the first prompt. When 3 appears, press `С/П` without entering
a number. The calculator stops again to request the second operand.
Enter 4 and resume to see 1. With 0 at the first prompt the final result
is 0 and there is no second request.

```mkpro
program AskIfNeeded {
  state { x: packed }
  x = READ() # Builtin names are case insensitive.
  pause(x)
  halt(x && read())
}
```

### A skipped input

Run this twice. The first number selects the path.

| First input | At the 7 | Further inputs | Result |
|---|---|---|---|
| 0 | Enter 3 and resume | None | 3 |
| 2 | Press `С/П` | 3, then 5 | 6 |

```mkpro
program Skip {
  state { x: packed }
  x = read()
  pause(7)
  halt((x && read()) + read())
}
```

### Keeping the answer in state

Enter 3 at the input stop. The function returns 3 and updates `x`.
Press `С/П` when the first 3 appears. The final display also reads 3.

```mkpro
program KeepAnswer {
  state { x: packed = 2 }
  fn ask() {
    x = read()
    return x
  }
  pause(ask())
  halt(x)
}
```

### Reading a manual entry

Enter 3 on the first pause and 5 on the second. The displays are
7, 4 and −2. Each `entered` uses the number already in X.

```mkpro
program Manual {
  state { x: counter 0..9 }
  pause(7)
  x = entered(0, 9)
  pause(x + 1)
  halt(x - entered())
}
```

### One answer after either prompt

Enter `1` or `0` to select a prompt. On the displayed `1` or `2`, enter `3`.
The program finishes at `3`. The call to `ask()` uses the answer from
the selected prompt. Replacing the final line with `halt(x + !read())`
and entering `0` on that prompt gives `x + 1`.

```mkpro
program AskOnce {
  state { x: packed }
  fn ask() { return read() }
  x = read()
  if x { pause(1) } else { pause(2) }
  halt(ask())
}
```

To try an input label, replace `halt(ask())` with this block. Enter `1` at
either prompt to see `7`. Any other answer gives `8`.

```mkpro
match 1 {
  read() => halt(7)
  otherwise => halt(8)
}
```

## Numeric labels and return values

This program displays `0`, `1`, then `7`. Neither the tiny first label
nor the large negative label matches zero. The last branch reads the
second slot using the constant index `K = 2`.

```mkpro
program NumericLabels {
  const K = sqrt(4)
  state {
    x: packed = 0
    slots: packed[1..2] = [3, 7]
  }
  fn large(value) { return value > 4 }
  fn remainder(value) { return value % 2 }
  pause(large(2))
  pause(remainder(7))
  match x {
    1E-13 => halt(8)
    -1E8 => halt(9)
    1 => halt(6)
    otherwise => halt(slots[K])
  }
}
```

Changing the final index to `1 / 3` is an error. Adding both `K` and `2`
as labels would repeat the same value.

### Comparing masks without a decimal carry

The bank contains fractional digits `0A`. The first label starts with `10`,
so the second arm runs. The result is `0`. Try replacing the label with
`bit_or(8.02, 8.08)` to get `1`.

```mkpro
program CompareMasks {
  state { a: packed[1..2] }
  a[1] = bit_set(8.02, 7)
  match a[1] {
    bit_mask(0) => halt(1)
    otherwise => halt(0)
  }
}
```

The following program compares the same masks in the installer, in a
function and in a computed label. Expect three zeroes. The old value
of `a[1]` and the number in `a[2]` have no bearing on the comparison.

```mkpro
program MaskLocations {
  state {
    a: packed[1..2] = [0, 2]
    initial: packed = bit_set(8.02, 7) == bit_mask(0)
  }
  fn equal(p, q) { return p == q }
  pause(initial)
  pause(equal(bit_set(8.02, 7), bit_mask(0)))
  a[1] = bit_set(8.02, 7)
  match a[1] {
    8 + 0.1 => halt(1)
    otherwise => halt(0)
  }
}
```

### A mask returned through a procedure

Enter 0 to stop at 3. Any other input passes a mask to `fill`.
The function stores it in `x` for `equal` to read. The result is 0
because the mask starts with fractional digits `0A` and the literal
starts with `10`.

```mkpro
program MaskExit {
  state { x: packed = 0 }
  fn fill(m) { x = m }
  fn equal() { return x == 8.1 }
  if read() { fill(bit_set(8.02, 7)) } else { halt(3) }
  halt(equal())
}
```

### Selecting a mask at run time

Enter 1 or 2. Both slots contain a mask with fractional digits `0A`.
The bit comparison with `10` in those positions gives 0. Neither the
loop nor the unused procedure changes the selected word.

```mkpro
program MaskSlots {
  state {
    i: counter 1..2
    a: packed[1..2] = [0, 0]
  }
  fn clear() { a[1] = 0 }
  i = read()
  a[1] = bit_set(8.02, 7)
  a[2] = bit_set(8.02, 7)
  loop { break }
  halt(a[i] == 8.1)
}
```

### A number or a mask

Enter 1 to select `7.1`, or 2 to select the mask with digits `0A`.
Neither value equals `8.1`, so both runs display 1. Change the last
line to `halt(x == bit_set(8.02, 7))`. The results are now 0 and 1.

```mkpro
program Mixed {
  state { x: packed }
  fn choose(t) {
    if t == 1 { return 7.1 }
    return bit_set(8.02, 7)
  }
  x = choose(read())
  halt(x != 8.1)
}
```

## Counting packed bits

Set bits 0 and 1 in the initial state, then test bit 0 in the main
program. The screens show 8.3 and 8.

```mkpro
program MaskPair {
  state { bits: packed = bit_or(bit_mask(0), bit_mask(1)) }
  pause(bits)
  halt(9 - bit_has(bits, 0))
}
```

The [guessing game](zagaday-tsifru.mkpro) counts set bits after XOR.
This smaller program counts them in a single input. Enter `8.7777777`
for 21, `8.0000777` for 9, `8.8888888` for 0 or `8.9999999` for 7.
The leading 8 keeps seven positions available to the logical AND.
The mask keeps the three low bits of each digit. For digits 0 through 7
the number of set bits is `digit - int(digit / 2) - int(digit / 4)`.

```mkpro
program CountBits {
  state {
    word: packed = 0
    total: counter 0..21 = 0
    remaining: counter 0..7 = 0
    digit: counter 0..7 = 0
    half: counter 0..3 = 0
  }
  word = read()
  word = frac(bit_and(word, 7.7777777))
  total = 0
  for remaining in 7..1 step -1 {
    word *= 10
    digit = int(word)
    half = int(digit / 2)
    total += digit - half - int(half / 2)
    word = frac(word)
  }
  halt(total)
}
```

## Scoring a move

This example gives 8 points for an integer from 1 through 15 except 10
and another 2 for beating the previous move. Both ranges share a single
fractional part check because the input is `packed`.
Try 0, 5, 5.5, 6, 10 and 11 for scores of 0, 8, 0, 10, 0 and 10.

```mkpro
program Points {
  state {
    move: packed
    previous: counter 0..15 = 5
    score: packed = 0
  }
  move = read()
  match move {
    1..9, 11..15 => score = (move > previous) * 2 + 8
    otherwise => score = 0
  }
  halt(score)
}
```

## Filling the raw stack

The fourth input needs a subtraction. The three earlier inputs stay in
their slots. The three additions give 10. Try `takes Y = n, X = n` with
a single `-` instruction to see 0, or `takes X = n` and `F x^{2}` to see 49.

```mkpro
program FourInputs {
  state {
    n: packed = 7
    result: packed
  }
  raw {
    takes T = 1, Z = 2, Y = 3, X = n - 3
    returns X -> result
    clobbers X, Y, Z, T, X1
    code {
      +
      +
      +
    }
  }
  halt(result)
}
```

### Ordered inputs

Calls in `takes` run in source order. The first call puts `1` in X, the
second puts `2` in Y. The result of `Y - X` is `1`. Reverse the slot names
to get `-1`. With `takes X = n, Y = tick()` the result is `1` again
because X retains the initial zero.

```mkpro
program OrderedInputs {
  state {
    n: packed = 0
    r: packed
  }
  fn tick() {
    n++
    return n
  }
  raw {
    takes X = tick(), Y = tick()
    returns X -> r
    clobbers X, Y, Z, T, X1
    code { - }
  }
  halt(r)
}
```

## Checking a computed value

The expression after `match` is evaluated once. One interval covers
all 256 byte values. Try inputs `-1`, `0`, `0.5`, `254` and `255`.
The corresponding results are `1`, `1`, `0`, `1` and `0`.

```mkpro
program NextByte {
  state { n: packed }
  n = read()
  match n + 1 {
    0..255 => halt(1)
    otherwise => halt(0)
  }
}
```

### Computed labels

This example shows `1`. The selector keeps its original value of zero.
The first call returns one. The second label evaluates to zero and
matches, so the final call never runs.

```mkpro
program Choose {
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

### A parameter and a keyboard answer

Enter 3 at the prompt showing 7. The result is 6. The argument
`y + 1` uses the original 2 and the function adds the new answer 3.

```mkpro
program Capture {
  state { y: packed = 2 }
  fn ask(t) {
    y = read()
    return y + t
  }
  pause(7)
  halt(ask(y + 1))
}
```

Insert `y = 5` just after `pause(7)`. Resume at 7 and enter 3 at the
next stop. Now the function receives 6 and returns 9.

## Calls and display order

The first field keeps the original digit. The second field uses the
result of `tick()` and occupies two places, so the display reads `102`.
`finish` takes exactly two arguments and halts without returning a value.
Both `finish(n)` and `halt(finish(n, n))` are compile errors.
`finish(n,,tick())` has an empty argument. With `--strict`,
`if 0 { halt(tik()) }` reports the misspelled function name.

```mkpro
program Pair {
  state { n: packed = 1 }
  fn tick() {
    n++
    return n
  }
  fn finish(a, b) {
    halt(a, b:02)
  }
  finish(n, tick())
}
```

The two factors below are both `3`. The pause shows `9`, then the final
screen shows `3` because `tick()` increments `n` exactly once.

```mkpro
program CountOnce {
  state { n: packed = 2 }
  fn tick() {
    n++
    return n
  }
  pause((n + 1) * tick())
  halt(n)
}
```

Function arguments follow the same order. The first screen shows the
saved value of `n + 1`, which is `3`. The second shows the new value of
`n`, also `3`. Even though `first` ignores `b`, `tick()` runs once.

```mkpro
program First {
  state { n: packed = 2 }
  fn tick() {
    n++
    return n
  }
  fn first(a, b) { return a }
  pause(first(n + 1, tick()))
  halt(n)
}
```

The next program saves a comparison in a flag and then displays another
comparison directly. The screens show `1` and `0`. Reversing the operands
in the assignment to `ok = 1 == get()` gives the same result.

```mkpro
program Equal {
  state { ok: flag }
  fn get() { return 1 }
  ok = get() == 1
  pause(ok)
  halt(get() == 3)
}
```

## Display fields

`pause`, `preview` and `halt` use the same fields. The two pauses here show
`1  2` and `1002`. The final screen reads `L01-02`. A visible prefix lets
the calculator keep both digits of the first number on a mixed screen.

```mkpro
program Fields {
  state {
    a: counter 1..9 = 1
    b: counter 0..99 = 2
  }
  pause(a, b:3)
  pause(a, b:03)
  halt("L", a:02, "-", b:02)
}
```

The function below can return 100, so its field uses three digits.
Enter 42 to see `1043` or 99 to see `1100`. Replacing `next(x)` with
`x + 1` leaves the field width unchanged.

```mkpro
program NextField {
  state { x: counter 0..99 }
  fn next(t) { return t + 1 }
  x = read()
  halt(1, next(x))
}
```

The next three screens all show `120`. The remainder is at most 99,
and the range of `b` guarantees two digits. A space mask would have
nothing to paint, so `:2` and `:02` cost the same here.

```mkpro
program Width {
  state {
    a: counter 1..9 = 1
    b: counter 10..99 = 20
  }
  pause(a, abs(b))
  pause(a, b % 1000:02)
  halt(a, b:2)
}
```

The square can reach `9801`, so it gets four places. The next two fields
need two places each. The screens read `10400`, `120` and `110`.
Even a draw with only one possible result advances the generator.

```mkpro
program Ranges {
  state {
    a: counter 1..9 = 1
    b: counter 0..99 = 20
  }
  pause(a, sqr(b))
  pause(a, random(20..20))
  halt(a, int(0.5 * b))
}
```

The sum can reach 198, so `sum(b, b)`, `b + b` and `b / 0.5` each
reserve three digits. Halving and doubling `b` is exact for this range.
The three screens show `1040`, `120` and `120`. The last draw advances
the generator once, just like `random(20..20)`.

```mkpro
program PackedSum {
  state {
    a: counter 1..9 = 1
    b: counter 0..99 = 20
  }
  pause(a, sum(b, b))
  pause(a, b / 2 * 2)
  halt(a, int(random(20, 21)))
}
```

Use nonnegative integers for combined fields. The compiler rejects
`pause(a, -1)`, `pause(a, 2.5)`, `pause(a, 1 / 3)`, `pause(a, sqrt(0.25))`,
`pause(a, sum(b, b):02)` and `pause(a, sqr(b):02)` here.
A single value such as `pause(2.5)` or `halt(-1)` needs no formatting.

This program prepares `1-20` and continues immediately. The pause shows
`1,20`. Press `С/П` to see the three digits of the quoted string.

```mkpro
program Fraction {
  state {
    a: counter 1..9 = 1
    b: counter 0..99 = 20
  }
  preview(a, "-", b + 0:02)
  pause(a, ".", b:02)
  halt("002")
}
```

Use explicit zero padding on the first field for a fixed number of digits.
This program pauses at `002`. Press `С/П` again to see `0027`.
[Clock](clock.mkpro) pads only the minutes. Its 33-cell main program
displays `905` at 9:05. Changing the line to `pause(hour:02, minute:02)`
displays `0905` and takes 38 cells in the main program.

```mkpro
program Code {
  state { code: counter 0..99 = 2 }
  pause(code:03)
  halt(code:03, 7)
}
```

[Game 100 Pig](game-100-pig.mkpro) resets `roll_count` at each turn.
Its range includes zero even though the first roll displays one.

### Adding two halves

Enter 23. The two halves are 11.5 each. The complete field is integral
and reserves three digits for values up to 256, so the display reads
`1023`. Replacing `sum(x / 2, x / 2)` with `x / 2 + x / 2` preserves
the width.

```mkpro
program HalfFields {
  state { x: counter 0..256 }
  x = read()
  halt(1, sum(x / 2, x / 2))
}
```

### Repeated fields and inferred widths

The screens read `22`, `202` and `103`. The last field ranges from
1 through 19, so its value 3 takes two places.

```mkpro
program RepeatField {
  state {
    n: counter 0..8 = 1
    x: counter -9..9 = -7
  }
  pause(n + 1, n + 1)
  pause(n + 1, (n + 1):02)
  halt(1, digit_add(x, 2, 1))
}
```

A field can contain fractions during evaluation and still take two
digits. Enter 23 to see `123` at both stops. Enter 2 for `102` and
then `123`.

```mkpro
program FieldWidth {
  state {
    x: counter 0..99
    v: counter[1..2] 0..99 = [23, 2]
  }
  x = read()
  pause(1, x / 2 + x / 2)
  halt(1, sum(v[1], v[1], -v[1]))
}
```

### Letters between digits

This program shows `1Е2`, then `01`, then `1`. Remove the quotes around
`1E2` for the numeric value 100.

```mkpro
program LiteralCells {
  state { x: packed }
  pause("1E2")
  pause("O1")
  halt(" 1 ")
}
```

### Spaces and the decimal point

The two displays read `1 2,3` and `0,5`. The point shares the preceding
cell. You can also write `pause("1 2.3")` and `halt(".5")`. A second
point would be ambiguous and is rejected.

```mkpro
program PointCells {
  state { x: packed }
  pause(1, " ", 2, ".", 3)
  halt(".", 5)
}
```

### Literal cells and inferred widths

Enter `2` at the `1 2` prompt. The middle position stays blank.
The next screen is `L02,02`, with two digits for each occurrence of `b`.

```mkpro
program LabelledFraction {
  state { b: counter 0..99 }
  pause("1 2")
  b = read()
  halt("L", b, ".", b)
}
```

### A small quotient

Enter `1E-50`. The first screen shows 0 and the second shows 1.
The quotient still has a positive fractional part even when the
calculator cannot display the quotient itself.

```mkpro
program SmallParts {
  state { x: packed }
  x = read()
  pause(sign(int(x / 1E51)))
  halt(sign(frac(x / 1E51)))
}
```

The sign can survive two calls. Enter `1E-99` to see 1 twice.
Enter `-1E-99` to see −1 twice.

```mkpro
program SmallSign {
  state { x: packed }
  fn tenth(t) { return t / 10 }
  x = read()
  pause(sign(tenth(tenth(x))))
  halt(sign(min(x / 10, 3)))
}
```

### A small product

Enter `1E-50`. The integer part is 0. Scaling the fractional part
back up before display gives `1E-51`. The last display is −1 because
the cube still has a sign inside the expression.

```mkpro
program SmallProduct {
  state {
    x: packed
    y: packed = 1E-51
  }
  x = read()
  pause(int(x * y))
  pause(frac(x * y) * 1E50)
  halt(sign(-(x ^ 3)))
}
```

## Logical conditions

- [Dangerous Loading](dangerous-loading.mkpro) checks `boat == 8 && loaded`
  before unloading.
- [Raja Yoga](raja-yoga.mkpro) uses `abs(effort) >= 4 || frac(effort)` to
  reject invalid moves. The `continue` keeps the board unchanged.
- [Game 100 Pig](game-100-pig.mkpro) uses `!choice` for a zero input.
- The [submarine example](podvodnaya-lodka-lazarev.mkpro)
  groups the detection checks with parentheses.

## Loops

The caller sees the return value `7`, the sum `6` and the final loop
counter `0`. The last decrement remains observable after the return.

```mkpro
program LastStep {
  state {
    i: counter 0..3
    r: packed = 0
  }
  fn total() {
    for i in 3..1 step -1 { r += i }
    return 7
  }
  pause(total())
  pause(r)
  halt(i)
}
```

- [E to 94 digits](e-94-digits.mkpro) counts down with `for n in 66..1 step -1`.
  The precision declaration `precision 94` requests the finite recurrence, not
  its limit: 65 iterations give the last two digits `23`, while 66 give `25`.
- [Guess the digit](zagaday-tsifru.mkpro) predicts from the high bit down
  with `for neuron_index in 1..3` and trains from the low bit up with
  `for neuron_index in 3..1 step -1`. Both loops use the same seven moves.
  Set the calculator to radians for `cos(correction)`. At each stop X shows
  the preceding prediction and Y holds the score. Enter one digit and press
  `С/П` once. The game treats 8 and 9 as 0 and 1.
- [Lunar Lander](lunar.mkpro) uses `break` to leave the flight loop before
  checking the landing speed.
- [Clock](clock.mkpro) uses `continue` to skip the hour update until the
  minute counter reaches 60.
- [Sea Battle](sea-battle.mkpro) uses `continue` to start the next turn
  with a negative ship count after a hit by the player.

For a precision boundary, try
`for i in 99999999..99999999 step 10 { pause(i) }` with `i: packed`.
It stops once at `99999999` and leaves the loop. With a step of one,
`1E8` still compares equal to the upper bound and the next step cannot
advance the counter. The compiler diagnoses this constant loop.

### Loop and branch stores

The three additions use 4, 3 and 2. The two displays are 2 and 9.
Replacing `j--` with `j = j - 1` gives the same result.

```mkpro
program RunningSum {
  state {
    i: packed
    j: packed = 5
    x: packed = 0
  }
  for i in 1..3 {
    j--
    x += j
  }
  pause(j)
  halt(x)
}
```

Enter 1 to take the branch. Both displays show 8. Enter 0 on a fresh
run and the displays show the original values 5 and 0.

```mkpro
program BranchCopy {
  state {
    j: packed = 5
    x: packed = 0
  }
  if read() {
    j = 8
    x = j
  }
  pause(j)
  halt(x)
}
```

### Constant result with an input

The first input supplies the base. The second is still requested even
though the function always returns three. Enter −2 and then 1 to see −8.

```mkpro
program CubeInput {
  fn cube(t) { return 3 }
  halt(read() ^ cube(read()))
}
```

## Board games

### Counting visible marks

Mark cells 1 and 2 in the first row. Both are visible from cell 1.
The intersection contributes one mark, giving a total of two.

```mkpro
program VisibleMarks {
  board field(0..9, 0..9)
  state {
    marks: cells(field) = 0
  }
  marks += 1
  marks += 2
  halt(line_count(marks, 1))
}
```

Load the setup program first, run it, then load the main program without
clearing the registers. On a rectangular board, type the row followed by
the column. For example, `32` means row 3, column 2. A leading zero is optional.

- In [Sea Battle](sea-battle.mkpro), put the fleet size (1–99) in X before
  setup. A nonnegative number is the calculator's shot. Enter a negative
  number if it hit you. Otherwise enter your own shot. A hit shows the
  negative number of enemy ships left and lets you shoot again immediately.
- In [Fox Hunt 100](fox-hunt-100.mkpro), put the fox count (1–100) in Y
  before setup. Enter a square at each stop. A miss shows the number of
  foxes on the same row, column or diagonal. A hit removes the fox.
- [Minesweeper 9×7](minesweeper-9x7.mkpro) uses rows 0–6 and
  [Minesweeper 9×9](minesweeper-9x9.mkpro) uses rows 1–9. Both use columns
  1–9. Enter the next probe right at the clue. Mines outside the eight
  adjacent squares do not count, even across a row boundary.
- In [River Battle](river-battle.mkpro), type a single digit from 0 to 9.
  Reply to the calculator's shot with 1 for a hit or 0 for a miss.
  You can still win on the seventh shot.

In [Dungeon](dungeon.mkpro) the first stop shows position and height.
Press `С/П` to see the eight wall heights. Enter 4 or 6 to move left or
right and 2 or 8 to move down or up. Each rejected move costs one life
and leaves the player in place. The third mistake ends the game.
At position 7 the last two rooms become the first two in the new view.
The calculator draws six more wall heights from 1 through 4.

### Removing the last mark

Choose any two cells from 0, 1, 10 and 11. The two inputs are still
read even though the result is always zero. Try `neighbor_count(m, q)`
or `q in m` in place of `line_count(m, q)`.

```mkpro
program ClearMark {
  board f(0..1, 0..1)
  state {
    a: coord(f)
    q: coord(f)
    m: cells(f) = 0
  }
  a = read()
  q = read()
  m += a
  m -= a
  halt(line_count(m, q))
}
```

### Two marks on a small board

Enter two marks and then a query. Valid cells are 0, 1, 10 and 11.
The result is the largest number of marks on a single line through
the query. To count adjacent marked cells instead, replace `line_count`
with `neighbor_count`.

```mkpro
program SquareMarks {
  board f(0..1, 0..1)
  state {
    a: coord(f)
    b: coord(f)
    q: coord(f)
    m: cells(f) = 0
  }
  a = read()
  b = read()
  q = read()
  m += a
  m += b
  halt(line_count(m, q))
}
```

| Marks | Query | `line_count` | `neighbor_count` |
|---|---:|---:|---:|
| 0, 1 | 0 | 2 | 1 |
| 0, 1 | 11 | 1 | 2 |
| 1, 1 | 1 | 1 | 0 |

Try `halt(1 + line_count(m, q))` for the three rows above. The
answers are 3, 2 and 2. The compiler can still use the coordinates
directly inside the addition.

## Raja Yoga

Reach two goals on each of eight stages. The [port](raja-yoga.mkpro) uses
the seed `0.3234636` from [Anvarov's walkthrough](https://sergeanvarov.github.io/russian/mk61/games/раджа-йога/раджа-йога.html).
To play another sequence, set `seed` to a number between 0 and 1 in the
source. Some sequences have no winning route.

Read the last four digits as positions counted from the right, from 0 to 6.
The digits before them give the number of goals left, including the current
one. The opening display `160267` breaks down as follows.

| Goals left | Player | Goal | Laziness | Old Age |
| ---: | ---: | ---: | ---: | ---: |
| 16 | 0 | 2 | 6 | 7 (off the left edge) |

Enter an integer from `-3` to `3` and press `С/П`. Negative moves go left,
positive moves go right. Jumping over a hazard is safe. A move past either
edge counts as waiting in place. A fractional or out-of-range entry counts
toward the score and repeats the prompt without moving anything.

Laziness takes one step toward you before you can claim the goal. Reaching
a goal resets Old Age to 7 and draws a new goal and Laziness. Otherwise
Old Age moves one cell right. Contact with either hazard or Old Age passing
the right edge ends the game at `-999`.

Try `-2`, `-1`, `3` to complete the first stage. Enter `-2` by pressing
`2`, `/-/`, `С/П`. After the three moves the display will read `140357`.
After the sixteenth goal the calculator shows your move count.

## 4x4 tic-tac-toe

The local `wrap` function preserves the rounded intermediate quotient
used by the original game. A large input such as `9999997` yields `0.8`,
which affects the cell mask. For ordinary board coordinates use
`grid_norm(9999997)` to get the integer column `1`.

From the repository root:

```sh
mk-pro compile examples/tic-tac-toe-4x4.mkpro --feature mk61 --ordinary-decimal-input --budget 105 --out all
```

The keyboard contract allows ordinary decimal numbers, including signed
and fractional coordinates. It does not restrict coordinates to 1 through 4.
It excludes fabricated BCD words and supernumbers. Without this option the
compiler must also support those inputs and the main listing does not fit.

1. Load the separate setup (at most 101 cells). Put `0` in X to play first
   or `4` to let the calculator open at (4, 4), then run setup.
2. Keep the registers, load the 105-cell main program and press `В/О С/П`.
3. Enter each move as `X ПП Y С/П`. The two openings use the same program.

## Size baselines

Sizes are the main-program regression expectations in
[example_sizes_test.cpp](../native/tests/example_sizes_test.cpp).
The reference column is the original listing span when known. Delta is
compiled size minus reference size. A dash means no measured reference.

| Example | MK-Pro | MK-61 ref | Delta |
| --- | ---: | ---: | ---: |
| [99-bottles.mkpro](99-bottles.mkpro) | 9 | 53 | -44 |
| [alaram.mkpro](alaram.mkpro) | 66 | - | - |
| [basic.mkpro](basic.mkpro) | 7 | - | - |
| [bochonok.mkpro](bochonok.mkpro) | 28 | 67 | -39 |
| [cave-highlevel-baseline.mkpro](cave-highlevel-baseline.mkpro) | 103 | 105 | -2 |
| [cave-sketch.mkpro](cave-sketch.mkpro) | 38 | 105 | -67 |
| [cave-treasure.mkpro](cave-treasure.mkpro) | 105 | 105 | 0 |
| [chet-nechet-3.mkpro](chet-nechet-3.mkpro) | 102 | 105 | -3 |
| [clock.mkpro](clock.mkpro) | 33 | 63 | -30 |
| [dangerous-loading.mkpro](dangerous-loading.mkpro) | 84 | 103 | -19 |
| [dungeon.mkpro](dungeon.mkpro) | 75 | - | - |
| [e-94-digits.mkpro](e-94-digits.mkpro) | 64 | 64 | 0 |
| [fox-hunt-100.mkpro](fox-hunt-100.mkpro) | 97 | 105 | -8 |
| [fox-hunt-mk61.mkpro](fox-hunt-mk61.mkpro) | 65 | 92 | -27 |
| [functions-demo.mkpro](functions-demo.mkpro) | 11 | - | - |
| [game-100-pig.mkpro](game-100-pig.mkpro) | 103 | 103 | 0 |
| [giants-country.mkpro](giants-country.mkpro) | 103 | - | - |
| [human.mkpro](human.mkpro) | 27 | - | - |
| [jack-pot.mkpro](jack-pot.mkpro) | 94 | - | - |
| [labyrinth777.mkpro](labyrinth777.mkpro) | 102 | 105 | -3 |
| [lunar.mkpro](lunar.mkpro) | 43 | - | - |
| [minesweeper-9x7.mkpro](minesweeper-9x7.mkpro) | 66 | - | - |
| [minesweeper-9x9.mkpro](minesweeper-9x9.mkpro) | 70 | 97 | -27 |
| [nekromant.mkpro](nekromant.mkpro) | 104 | 105 | -1 |
| [podvodnaya-lodka-lazarev.mkpro](podvodnaya-lodka-lazarev.mkpro) | 105 | 105 | 0 |
| [raja-yoga.mkpro](raja-yoga.mkpro) | 97 | 98 | -1 |
| [rambo-iii.mkpro](rambo-iii.mkpro) | 103 | - | - |
| [river-battle.mkpro](river-battle.mkpro) | 89 | - | - |
| [sea-battle.mkpro](sea-battle.mkpro) | 63 | 102 | -39 |
| [teleport.mkpro](teleport.mkpro) | 96 | 105 | -9 |
| [tic-tac-toe.mkpro](tic-tac-toe.mkpro) | 105 | - | - |
| [tic-tac-toe-4x4.mkpro](tic-tac-toe-4x4.mkpro) | 105 | 105 | 0 |
| [tiny-game.mkpro](tiny-game.mkpro) | 23 | - | - |
| [treasure-hunter-2.mkpro](treasure-hunter-2.mkpro) | 103 | 105 | -2 |
| [wumpus.mkpro](wumpus.mkpro) | 105 | - | - |
| [zagaday-tsifru.mkpro](zagaday-tsifru.mkpro) | 101 | 105 | -4 |
