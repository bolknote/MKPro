# Hardware representations after allocation

These are alternatives, not extra assumptions about all MK-Pro programs.
They do not change the source syntax, use names as heuristics or grant an
extra register. Compare the *linked* listing. Timed preparation and ordinary
setup are separate from the main cell count.

* **Sign projections.** After ordinary sign packing, close a carrier's set of
  nonzero integer values under all its assignments, starting with both signs.
  When the entire truth table equals a sign test, use that test directly.
  A write that negates every member becomes a sign change. Reject open sets,
  zero, rounded intermediates, aliases and unmodelled writes. A declared
  counter interval alone is not evidence.
* **T broadcast.** Loading an operand and lifting it twice puts three copies
  below the seed. A binary pop copies T back into Z and keeps T available.
  This pays for itself after more than three pushes. Use only commutative
  reductions whose whole integer envelope fits the machine.
* **FL mantissa step.** For a canonical eight-digit negative integer with
  magnitude greater than 10000000, decrementing the mantissa increments
  the signed value. The positive form decrements it. Both take the branch.
  Do not extend this identity to shorter words, zero, fractions, or a step
  that produces a leading zero.
* **Monotone branch.** On the proved positive lattice of small integers
  (also divided by 2, 4, 5 or 8), lg(x) and x-1 induce the same zero/sign
  partition. They are not interchangeable as numeric results.

Late replacements require relocatable, symbolic direct control, unique
execution contexts and a proof that every different stack word, including
X1 and X2, disappears before observation. The compiler retains the original
if the candidate cannot be linked, needs a different ordinary setup or fails
its final proof gate. Raw instructions, formal entries, executable address
operands and unresolved control do not qualify.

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

Both startup mechanisms require ROM-specific effects. The timed Ms protocol
is not a claim about keyboard timing on all physical calculators.
