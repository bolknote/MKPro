# Measuring optimization impact

Use a Release build from the repository root. No fixture or golden file needs
to be edited. The size of an arithmetic search window is not a size result.

```sh
cmake --build build/native --target mkpro-native mkpro_optimization_impact
export MKPRO_NATIVE_LAYOUT_JOBS=4
build/native/native/mkpro-native explain examples/minesweeper-9x7.mkpro
build/native/native/mkpro-native explain examples/minesweeper-9x7.mkpro --disable-optimization finite-domain-arithmetic
build/native/native/mkpro-native explain examples/minesweeper-9x7.mkpro --finite-domain-work 1 --out json
build/native/native/mkpro_optimization_impact > build/impact.tsv
build/native/native/mkpro_optimization_impact --allow-ms --return-stack-script > build/impact-startup.tsv
```

The runner accepts individual source paths, or walks all examples in order.
Each row compares the enabled result with **one** disabled alternative.
The registry is in `mkpro/core/optimization_controls.hpp`. A lowering switch
requires another root; a late switch can share the input to finalization.
Both sides run all subsequent selection and publication checks. The replay
test compares independent full builds against checkpoint replay.

* `saved` = off_main - main; positive values are wins. `setup_saved` is
  independent, never subtracted from the main program. Effects are marginal:
  substitutions can overlap or have another equally short solution. Do not
  add deltas from different rows.
* A manual startup is a separate cost. The protocol options permit, but do
  not force, use of these mechanisms. Compare rows within a profile. No
  control listing is reported as NA, not as zero cells. The code comparison
  covers main and setup bytes, not a proof of behavioral equivalence.
* `terminal5f` records a terminal word display. This is a required output
  encoding, not an optional substitute for a normal decimal halt. There is
  no fictitious smaller display to compare it with.
* The sign switch controls projection of an existing packed sign, not the
  original allocation of a sign carrier.

`--finite-domain-work N` is a deterministic synthesis budget, distinct from
the program cell limit `--budget`. Work includes attempted steps and the
rows evaluated for uncached operations. Using the last unit is allowed.
A failed charge discards the whole arithmetic proposal, including completed
windows. Other passes can still improve the incumbent. Numeric proof budgets
are independent and their failures are identified in the reason.

`explain` prints the late-stage decision trace. With JSON output it is
`report.optimizationDecisions`. Before/after counts refer to that stage.
A replaced root has status `superseded`, not a second cumulative saving.
Use the paired runner for the net impact after all competing alternatives.

## Pair measurements

```sh
build/native/native/mkpro_optimization_impact --pairs > build/impact-pairs.tsv
build/native/native/mkpro-native explain examples/minesweeper-9x7.mkpro --disable-optimization finite-domain-arithmetic,finite-word-predicate
```

For each unordered pair A,B, all unrelated alternatives stay enabled.
The four arms report main cells, setup cells and manual startup separately:
`on`, `no_a`, `no_b`, `neither`. The joint saving is `neither - on`.
Interaction is `no_a + no_b - on - neither`: positive means the combined
saving exceeds the sum of the isolated savings, negative means overlap.
Zero includes independent savings and no change. Status describes main
cells only. If a listing is unavailable, its sizes and all derived deltas
are `NA`. Compare startup contracts before interpreting a saving.

Repeated trials share a lowering root only when the disabled lowering
switches coincide. Every trial redoes the late layout decisions. The
ordinary compiler does not run the pair matrix. It compares arithmetic
followed by a hardware representation against the reverse order, rebuilding
the proofs on the intermediate image. A selected manual startup is never
passed through another layout rewrite.

The finite-word pass propagates possible normalized words through matched
control-flow edges. A digit before a store is redundant only when every
incoming context proves that very word in X and the displaced stack and
entry state are dead on the delivered graph. An unvalidated input is not a
canonical word just because it passed a comparison.
