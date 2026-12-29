# Hardware representations after allocation

These are alternatives, not extra assumptions about all MK-Pro programs.
They do not change the source syntax, use names as heuristics or grant an
extra register. Compare the *linked* listing. Timed preparation and ordinary
setup are separate from the main cell count.

* **Sign projections.** After ordinary sign packing, close a carrier's set of
  nonzero integer values under all its assignments, starting with both signs.
  When the entire truth table equals a sign test, use that test directly.
  A write (including a compound update) can negate the carrier, force
  its sign or clear the sign. Check the old value as well as the RHS.
  Reject open sets, zero, rounded intermediates, aliases and unmodelled writes. A declared
  counter interval alone is not evidence.
* **T broadcast.** Loading an operand and lifting it twice puts three copies
  below the seed. A binary pop copies T back into Z and keeps T available.
  This pays for itself after more than three pushes. Only consume a copy
  through exact addition or multiplication. Other push/pop pairs, including
  subtraction, may intervene if the whole integer envelope still fits.
* **FL mantissa step.** For a canonical eight-digit negative integer with
  magnitude greater than 10000000, decrementing the mantissa increments
  the signed value. The positive form decrements it. Both take the branch.
  The branch may target its own continuation; charge the address even then.
  Private positive countdowns allow reversed predicates and a separate
  seed if no intervening operation can inspect or redefine the counter.
  Do not extend this identity to shorter words, zero, fractions, or a step
  that produces a leading zero.
* **Monotone branch.** On the proved positive lattice of small integers
  (also divided by 2, 4, 5 or 8), lg(x) and x-1 induce the same zero/sign
  partition. They are not interchangeable as numeric results. At calls,
  trace individual return contexts, including duplicated fractions of the
  same producer. Recheck both continuations on the final execution graph.
* **Finite partitions.** Enumerate the Cartesian product of immutable inputs.
  Test AND, OR and XOR on the aligned decimal mantissas and reject any
  nondecimal projected nibble. A shorter threshold must preserve the branch
  partition exactly, not merely be close to the literal. Use scaled integers
  for this test; on integer inputs pi is strictly between 3 and 4.

Local rewrites require relocatable control. A rewrite across calls requires
matching projected graphs and return stacks. Every rewrite requires proof
that each different stack word, including
X1 and X2, disappears before observation. The compiler retains the original
if the candidate cannot be linked, needs a different ordinary setup or fails
its final proof gate. An isolated byte-locked NOP can remain untouched
outside a comparison proof; it is still a barrier for dataflow. No rewrite
of raw instructions or reliance on an unresolved transfer is permitted.

## Runtime storage

With `--allow-ms`, number repeated pure integer expressions by opcode and
reaching register definitions. Compare the cost of retaining the computed
result, borrowing a register that is overwritten before its next read, and
saving to U. The last choice needs no timed startup but pays for both
fixed-position routines, their calls and the jump around them. The writer
clobbers R9; reject any live use. The routines do not preserve the stack.
Do not recycle their addresses as relocatable code.

## Optional startup protocols

* **Repeated U reads** require `--allow-ms` and stock MK-61 memory.
  This is different from the one-shot F-marker load described in
  [ms-affine.md](ms-affine.md). After ordinary setup and loading the main
  image, run the emitted timed startup sequence at memory phase 1. R1 and
  R7 must be unused. A shared [scalar reader](24-pustyshka-program-protocol.md)
  at 06 returns U in X, not a stack-preserving push. It can be called several
  times, including in a loop. Replacement sites must store the complete
  positive integer and recover the other lanes. All calls, padding, the
  reader and any jump around it count towards size. No arbitrary relocation
  of the reader, or repeated consumption of the F marker, is implied.
* **Exponent-selected entry** requires the explicit return-stack script
  option and output carrying manual startup steps. On the stock ROM the
  product 10^(2+10d) times 2·10^99 times 10^99 selects PC 20+d for
  d=0..9. Its reciprocal (F followed by the division key) selects PC 79-d.
  F followed by comma then run starts at that PC, without resetting to 00.
  This can eliminate the two cells of a symbolic start jump. Unlike the
  separate return-script technique, this variant does not consume any return
  digits: it excludes calls and returns and requires the first block to erase
  the incoming stack. It does not treat the long monster as an ordinary
  decimal constant. A fresh manual start is required on restart.
  For the complementary order, startup may instead take F lg and defer
  the integer projection to the first instruction. A decimal shift is
  admissible only when exact and shorter than spelling the whole number.

Both startup mechanisms require ROM-specific effects. The timed Ms protocol
is not a claim about keyboard timing on all physical calculators.
