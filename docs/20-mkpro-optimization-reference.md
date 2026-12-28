# MK-Pro Optimization and Lowering Strategy Reference

## A logical mask can also address code

A stable internal register read only by a logical AND, OR or XOR followed by
fractional part can carry a different decimal address without changing its
seven logical mantissa digits. For example, `12345678` and `42.345678` carry
the same payload but select addresses 78 and 42. An indirect call changes
`42.345678` into `00000042`, so this representation is only available when
all mask reads precede the first flow use on every path. Subsequent calls
must still select the same address. Arithmetic observations, indirect memory
aliases and a visible old X block this rewrite. No assumption about the other
logical operand is needed, even for raw BCD.
The erasure planner checks both instruction graphs. A tagged preload makes
publication repeat the proof on the final image; an earlier direct call later
converted into an indirect one can otherwise destroy the mask prematurely.

## Reusing a checked bitmap processor

`guarded-tuple-processor` offers an alternative when a checked bitmap union
and a later unchecked union call the same continuation with different literal
arguments. It does not change the user's first test into an intersection test:
an empty or partially present multi-bit mask would make that substitution wrong.

The second entry must carry the saved bit index or both cell coordinates from one successful admission
test against the same version of the bitmap. A bounded, path-sensitive scan
keeps paths without a capture separate, follows ordinary procedure calls and
accounts for the MK-61's special ordering of zero in `Кmax`. It rejects
incomplete tuples, stale masks, opaque effects and any returning path with no
witness. Only integral, single-bit mask coordinates qualify. Snapshot reads
outside the original check and continuations which change either comparison
operand also prevent sharing. The alternative is priced as machine code; being
able to prove admission is not evidence of a size saving.

When the rejection arm always halts, it moves into the shared processor and
the caller needs no second comparison. Each additional unchecked entry needs
its own witness for the current bitmap, not just one from an earlier update.

Binary operators and builtins protect a pending operand when a pure expression
uses all four stack slots or leaves an extra value in Y, as `К max` does.
`full-stack-late-operand` evaluates that expression first if the pending
scalar can be loaded independently. For example, `2 + max0(a, b)` loads
the two variables, executes `К max`, enters `2` and adds. Subtraction and
division restore the original operand order with a swap. Values that cannot
be reloaded safely are saved before evaluation.

The X2 evaluator memoizes completed numeric and shape queries separately.
For a serialized expression, every operand is a strictly shorter substring.
An existing recursion guard containing a key no longer than the query bypasses
the memo; neither an unrestricted hit nor a cached miss can override a cut.
Memory limits evict facts from the cache, never from the proof itself.

## Joint scalar domains, allocation and continuation placement

Non-adjacent copies, including shared callee argument stores, can be discovered
from grounded full-machine-word congruences between X and a physical register
in every exact incoming context. The ordinary adjacent-copy theorem is reused:
source writes, indirect observations and old-destination demand still constrain
forwarding and any delayed materialization. Unknown/raw recall normalization is
not equality. This independent bounded producer feeds the same allocation,
finite coefficient encoding and selector-placement product; its neutral and
historical roots remain independent alternatives.

Over-budget stock artifacts can also reopen a certified shared side-space
continuation before hardware/copy epoch allocation. The original folded roots
remain available. The prospective topology keeps the old encoded target
origins, charges every duplicated command to the same four-cell transaction
growth allowance, and rebuilds definition webs before literal storage and final
placement. A bare inverse does not enter that expensive closure: the complete
allocator must first prove a changed hardware/copy epoch assignment. It is not
a separately publishable artifact. Repeated folding keeps its generated command
annotations idempotent instead of manufacturing different cache identities.
Raw commands, missing
identities, incompatible formal counters and observable hidden-state changes
still reject the inverse. Final net size is compared with the original root,
not with the enlarged topology.

Hardware storage-affinity requests are also derived from actual ordinary
definition epochs and indirect-memory/FL anchors when a regenerated ABI has no
copied-store provenance. Recent epochs are enumerated fairly by physical home
and hardware class. Untagged roots synthesize home-eviction cycles: a hardware
affinity, a self-indexed reload destination, and a recent ordinary definition
occupying the requested hardware home are proposed together. This avoids
guessing a Cartesian product of unrelated first-store pairs. They compose with
the existing self-reload and third-home
requests. Every request is independently re-proved by the complete interference,
alias, typed-input and formal-frame allocator; an affinity is not an equality
certificate. Historical tagged-root budgets and order are unchanged. A neutral
formal-capable root retains its normalized command identities even if no copy
rewrite applies, allowing subsequent encoding/allocation/layout to meet.

Expanding a neutral root from delivered numeric targets to symbolic identities,
and the new formal identity lane, require structural work for this compound family:
copy-origin continuation, self-indexed reload displacement, a closed preload
sign epoch, or available storage for a multi-cell literal. Unknown physical
effects remain conservative candidates. Unrelated ordinary identity roots keep
their original frozen artifacts, rather than replaying an expanded symbolic
search. Historical frozen roots and real transformations retain their complete budgets; this
is not a time/depth cutoff or a weakened proof. The gate avoids replaying the
whole compound allocation search on unrelated newly normalized roots.

Storage demand uses the whole program's physical instruction footprint, not
an opaque callee/manual-command summary. Direct accesses and FL name their
actual home; indirect memory adds every authoritative alias (unknown aliases
remain conservative). This is only an admission heuristic: the subsequent
lifetime, input-boundary, numeric, CFG and return proofs remain unchanged.

A lazy sign-only storage projection can compose independently of null-callback
completion. It normalizes ordinary-data callers and decodes affected recalls
using the same packed-sign, reaching-definition, alias and hidden-state proofs,
with a separately budgeted ordinary positive-range proof when a ROM sign-byte
certificate is unavailable. Unknown keyboard values and uninitialized homes do
not acquire a sign or ordinary-value assumption. The rewrite does not move a
return label into a longer dispatcher. The parametric lane
prices this alternative with addressed return pooling before fixing geometry;
the existing compound null-callback law remains an independent candidate.

A proved private order-only scalar domain remains open while the optimizer
chooses register epochs, addressed return pooling and shared continuations.
Equation-bearing allocation roots enter this closure before ordinary placement
can reject them. The unchanged discrete frontier keeps its own budget and
incumbent; a parametric closure also runs when no profitable discrete first edge
exists. Debt is priced against the immutable transaction root, not an
intermediate coloring or a historical scalar seed. The selected scalar must
still equal its delivered callback address, and that complete-family witness is
rechecked after any finalizer, together with final CFG and return obligations.

The negative-only relational preflight follows an indirect memory command
without numeric alias facts only when all declared targets have the same
relational transfer. Unresolved paths defer to the original bounded proof;
they cannot hide an independent structural rejection. The bounded numeric
solver keeps compact sorted dependency rows and reuses exact small-integer
selector decodes in one model. It preserves the same transfer and join
order, work charges, domain, and layout candidate budgets.

Before asking for a parametric numeric domain, a negative-only geometry
check may prove that even the widest scalar and selector address windows
cannot fit. It includes formal anchors, projected component widths and
the official-BCD fallback, and does not let disjoint gaps spend the same
component twice. The subset search allows padding at any seam and retains
the earliest reachable end for each subset. Exhaustion is inconclusive.
Successful geometry still goes through the original bounded numeric proof,
exact packer, selector binding and final hardware CFG validation.

The gapless packer replays completely explored failed suffixes by their
placed-component subset. A subset determines the next address without
padding. Replay charges the original search work, including when a later
padding search receives the remaining budget; a cutoff uses the original
traversal. The single-winner literal lane also uses its actual incumbent as
the placement limit when there is no finalizer to repay temporary growth.

The packed row mask derives its coefficient from the exact integer
exponent bounds for `int(10^(row * coefficient))`. The generated width-four
value retains the existing three-decimal precision and six-digit fixed
address prefix. This preserves its verified ROM behavior on both integer
and fractional boundary coordinates; it does not certify other widths.

A squared deviation of a packed fractional digit from an explicit decimal
constant can use the existing scoring and accumulator ABI. The first
constant center selects the shared family; other centers retain their
separate arithmetic. A source-defined builtin or a historical two-argument
scoring call is not silently rebound to a different center. A top-level
start choice comparing a named single-digit constant with a digit is
resolved before input protocol and procedure planning.

Completed joint searches without callbacks are memoized by the complete typed
artifact, initializer ownership, frozen machine context,
all frontier limits and preload-completeness contract. A bounded compilation
scope shares completed outcomes across layout workers, while standalone
searches keep a thread-local fallback. A frontier never waits for another
in-flight frontier. Arbitrary finalizers and continuation callbacks are never
cached. A hit returns the exact artifact and statistics; a miss retains the
full search budget.

Pure joint search does not consume its incoming report history. Its cache
stores a relative winning suffix only when the result retains the exact input
prefix, and installs that suffix after the current caller's reports on reuse.
No source/static-gate evidence is borrowed from the previous caller. Contextual
transaction caches and callback finalizer memos still key the complete history,
because those consumers can inspect it.

Within one joint invocation, revisiting an identical pending node reuses both
its discrete and parametric literal closure. Equality includes target equations,
encoded-selector origins, numeric-certificate identity, complete typed items,
and initializer ownership. Identical chunks of typed items are owned once per
frontier; a hash collision cannot merge different instructions or metadata.
With a finalizer, proof-report history remains part of the key. Without one,
the same pending artifact cannot improve on the first such path, so report-only
changes need not start a new search. Different pending bindings are not merged.

The frozen machine context excludes only independently audited source-only
switches: alternating-argument promotion, source zero-underflow regeneration,
the frontend wall-clock threshold, source logical assignments/share hints,
logical-allocation probe/repair/class/DSE switches, source helper-argument ABIs,
general frontend constant-pool planning and the source candidate-search switch.
They have no consumers in the machine proof/placement dependencies; their
emitted effects remain in the exact typed artifact. Fast-frontier selection,
physical preload reservations and all other options remain keyed. Completed
winning contextual frontiers are cached as well as empty ones. The source
compiler cache and arbitrary-callback finalizers retain their full contexts.

## Scalar ordinary-value closure

Scalar range queries retain a separate ordinary-decimal value invariant even
when an interval widens or a literal exceeds the interval domain. A subsequent
`K frac` can recover `[-1, 1]`, allowing normal arithmetic consumers to establish
new finite bounds. Requesting only X does not discard this value-class proof.
Unknown input and raw words remain unknown; no machine-magnitude bound or loop
count is invented. Normal-result closure is not arithmetic totality, canonical
memory equality or permission to replace the hardware's zero-sensitive `Kmax`.
Existing representation, liveness and final-layout proofs still price and
validate every optimization enabled by the recovered ranges.

## In-place finite-epoch exit decoding

A finite carrier can be restored by an exact unary decoder followed by its
original-register store, not only by exponent adjustment or a literal seed.
Every admitted row must decode to the original value at the same true-predicate
fallthrough, with no extra external entry. The complete relational proof checks
the changed last-X, X2, stack and subsequent consumers. The decoder and store are
both charged, and historical recovery candidates keep their independent search.
An exact-context read-before-overwrite analysis filters unnecessary carrier
stores; value-only exit decoding retains its original candidates and budget.

Raw coefficient epochs remain unsupported across opaque reductions or
predicates: ordinary decoders do not establish an ordinary-real interpretation
of a raw BCD word. In particular, this does not
replace hardware `Kmax` with safe mathematical maximum or alter its zero quirks.

## Continuing a completed optimizer root

An exhaustive portfolio retains the completed bounded incumbent and can continue
its actual emitted IR, rather than restarting only from default source lowering.
The immutable continuation records the exact winning lowering options separately
from nonwinning geometry checkpoints. A resumed root keeps those ABI, allocation,
selector and memory-model choices; only exploration policy and requested budget
change. Cross-model replay still requires the separate transport proof.

The continuation uses the existing bounded joint representation/layout frontier,
finalization fixed point and final static gates. It cannot publish an unresolved
artifact, replace an incumbent with a larger result, or clear unrelated errors.
JSON/explain reports `optimizer-search-root-continuation`, its actual before/after
cell counts and whether the root was resumed, rejected or did not improve.

Read-only proof/layout consumers share immutable authoritative CFG snapshots.
Cache identity still includes every machine-item field and all CFG options; the
16-entry/65536-state limits are unchanged. The mutable value API remains an
independent copy, and outstanding snapshots survive eviction. Internal exact
return-context keys store at most five frames inline, preserving active-frame
lexicographic order, traversal, formal counters and all previous failure limits.
These changes reduce allocation/copy work, not proof coverage or candidate cost.

Compilation workers can reuse a recent completed CFG, selector or projection
snapshot after the same full-key check without acquiring the shared shard lock.
The worker tier uses weak references tied to the current compilation owner;
it does not extend the shared cache's retention or publish partial proofs.

This is an implementation-level reference for the current translator in this
repository. It describes what the compiler optimizes and lowers, where each
optimization is applied, and how to read reported capabilities.
It is the canonical home for detailed optimization lists and pass-order notes;
the MK-Pro language reference keeps only the source-level optimizer contract.

The translator runs on MK-Pro source and emits MK-61 program bytes. Optimizations are selected only when semantics are preserved under the selected MK-61 exact-machine profile. If an optimization is skipped, it is usually because the prerequisite constraints, control-flow shape, or machine feature preconditions were not met.

### Register placement across setup and main

A value supplied by the installer does not necessarily pin its physical register
in the main program. When a checked or derived initializer occupies a scratch
register needed for an indirect store, the compiler can rerun allocation with a
different assignment and submit the resulting code to the ordinary layout search.
The original allocation remains a candidate. A machine-level swap must carry the
initializer and its logical owner together; the rebuilt installer must differ only
by the same register renaming. An unproved alias or physical register observation
blocks the swap.

For range proofs the compiler can split small, finite setup domains. Two reads of
the same setup slot share one choice; independent slots have independent choices.
A rewrite must hold in every case. Splitting proofs neither specializes the
executable installer nor narrows the keyboard input accepted by the main program.
To transport a checked indirect-flow selector between hardware profiles, each
canonical startup word must give the same target and selector writeback on both;
numeric bounds alone do not establish this for arbitrary computed words.

When an indirect transfer or return appears to enter the middle of a selector's
decimal literal, the verifier can consult the final execution graph. All entries
into each protected cell must then be ordinary fallthrough from the preceding
cell. A real branch, an external entry, or an unresolved graph cannot discharge
the check. Different callers may still reach the shared store after the digits.

### Resumable input and immutable constants

`resumable-input-constant-reuse` lowers a one-digit nonzero literal immediately
after a resumable input boundary to a recall of an already initialized,
immutable state register with the same value. It allocates no additional
register and does not identify programs or game-specific expressions.

The proof checks all source bodies and rules for writes, rejects unsupported
effects, stack initializers and pre-existing physical aliases, and emits an
ordinary register use for subsequent liveness and coalescing. Mutable values
remain ineligible. The rule applies only to ordinary literals, not proof-owned
addresses or reserved stack literals.

A resumed `S/P` does not finalize numeric input. DSE therefore preserves a
seemingly dead store when it is the required separator before digit entry,
including fused `pause`/`read` stops. A proved constant recall finalizes entry
without that extra separator. ROM tests cover multi-digit and fractional input,
mutable-state rejection, and the independent gameplay contracts of Labyrinth777
and Tic-Tac-Toe in normal and fast compilation modes.

Executable setup preserves non-decimal address selectors through the existing
BCD display-literal synthesis (`formal-address-preload-encoding`). Physical
addresses 100-104 require A0-A4 words, not decimal 100-104, whose last two digits
would redirect indirect flow to 00-04. The selected address-space model also
governs A5-B1 in the 112-cell profile. Ordinary numeric data and the original
preload reports/provenance are unchanged. ROM coverage checks repeated indirect
transfers through the synthesized stock-model words and separately checks the
expanded-profile words.

## 1) Compilation flow and optimization scope

### Joint selector allocation and erasure

Whole immutable call families can be released into symbolic direct calls while
removing a redundant literal, then assigned and placed together. This admits
selector permutations which have no profitable intermediate layout. The solver
transports existing address debts by command identity and checks the final
literal/data equality, all delivered selectors, aliases, typed external entries,
stack/X1/X2 and exact return contexts independently. An unobserved, unwritten
preload remains an assignable address home after its old calls are released.

The extension tries at most twelve transactions, each releasing at most three
families and eight operands, retaining at most four alternatives. It runs after
the established searches, from their fully finalized winner, in a separate
frontier. A two-cell intermediate debt is reported, never published as a saving;
the complete-artifact finalizer must produce a strictly smaller result. Continuous
numeric resume calls may change direct/indirect spelling only with the same
protocol and phase. Single-step input and opaque/manual observations remain
protected. See [joint representation search](joint-representation-search.md).

The optimizer works in multiple passes, not in a single “on/off” mode.

1. Parse and normalize source.
2. Run source-level rewrites over MK-Pro AST.
3. Estimate intent, ranges, and live state usage.
4. Allocate registers and infer storage strategies.
5. Build display lowering strategy.
6. Perform lowering of high-level statements, reads, displays, dispatches, functions, and spatial helpers.
7. Run a set of IR-level optimization passes iteratively.
8. Run layout and apply layout-sensitive indirect/dark-entry candidates.
9. Optionally compile and optimize setup program (for initializers requiring work).
10. Select the best lowering variant by cell count under the selected feature
    profile's official window (105 cells for `mk61`, 112 cells for
    `mk61s-mini-expand`), using estimated startup+program cost as a tie-break
    for over-budget variants.

For over-budget programs, compile retries include candidate demotions (constant demotion, helper-shape changes) that can free a selector register and enable stronger indirect flow lowering.

### Natural-layout search cost

Component placement uses a suffix subset-sum lower bound on unavoidable gap
padding. Each physical gap independently receives the best subset of remaining
component lengths, so sharing a hypothetical component between gaps only makes
the bound optimistic. A state is rejected only when even that lower bound exceeds
its padding budget. Passing the bound is never a placement or semantic proof.

Within one natural-layout invocation, identical geometry queries reuse their
deterministic result (including failure). The key includes ordered component
lengths, main component, fixed and bounded placement constraints, padding budget,
bounded-address limit, and DP state cap. The cache does not reuse command
identities or CFG/stack/X2/selector proofs. Reaching its entry cap merely stops
new cache insertions; candidate enumeration continues unchanged.

The symbolic X2 fixed point is also demand-driven. Ordinary call/jump
substitutions with identical transfers do not construct it. The first
conditional proof which needs symbolic entry equality or paired reconvergence
computes the same must-analysis as before and shares it across placement trials.
The eager differential-test mode preserves the identical artifact and search
budgets; laziness does not weaken a proof or truncate an analysis.

## 2) Sources of reported information

Use `mk-pro --out json` or `mk-pro explain` to inspect:

- `report.optimizations` — exact optimization names that fired.
- `report.optimizer` — capability matrix (`active`, `considered`, `planned`, `candidate`).
- `report.proofs` — explicit proofs that some rewrites depended on.
- `report.machineFeaturesUsed` — machine-feature tactics enabled by successful transformations.
- `report.preloads` and `report.setupProgram` — auto-initialization strategy.
- `report.sizeAttribution` — final helper/body/call-site costs and rejected
  size opportunities. Listing entries preserve source-level `recall name` and
  `set name` labels, so register spill costs can be traced to concrete state
  values before scheduler work. The companion `helpers` array groups matching
  helper body and call-site rows by label, reporting `totalCells`, `bodyCells`,
  `callSiteCells`, and call counts so expensive helpers can be ranked without
  manually joining the listing entries. The `helperSpills` array joins helper
  bodies back to their internal `recall name` / `set name` cells, exposing cases
  where a shared helper is locally cheap but still reloads values that a future
  value-aware scheduler might carry through X/Y/Z/T at selected call sites.
  When helper-local stack inputs cross nested helper calls, the helper summary
  reports the live-input preservation matrix and callee ABI cost model. The
  normalized `valueAwareSchedulerPlanStatus` key is copied onto both helper
  summaries and helper-register-traffic opportunities, so state-output-only,
  mixed-state, no-profitable-input, and callee-ABI-limited cases can be grouped
  without guessing which specialized status key is present. Stack-input
  candidates are fail-closed over the delivered CFG: a helper body ends at a
  straight-line `В/О`, and a store/recall pair is not called local when it
  crosses a branch, call, stop, return, or externally addressable entry.
  Control-crossing values remain visible under
  `valueAwareMixedStateControlCrossingNames` and are excluded from estimated
  stack-carrier savings with the normalized
  `control-crossing-state-not-stack-carrier` plan status. Stack-input
  `recall-before-store` lifetimes are likewise charged as persistent state
  updates with zero direct scheduler savings; they are never treated as
  removable temporary spills solely because both accesses occur in one helper.
  Stack-input scheduler rows also expose `valueAwareStackInputProfitBreakdown` plus the
  best input's net and additional recall cells needed to become profitable, so
  `no-profitable-stack-input-materialization` reports say which materialization
  cost is blocking the pass rather than just naming the rejected input set.
  Break-even inputs are kept separate as `valueAwareBreakEvenStackInputNames`
  and the corpus script prints them as `breakEven=...`, so a zero-net helper is
  not confused with either a missing proof or a negative materialization case.
  The same script prints both grouped stalled actions and the top individual
  stalled rows, including `blocker=...`, so layout and scheduler blockers can be
  traced back to concrete files and candidate variants before changing codegen.
  `valueAwareStackInputMaterializeCellsByName` refines that cost per input as
  inserted call-site recalls minus immediate pre-call recalls that already
  materialize the same value, and direct-stack-fit rows summarize the remaining
  inserted/existing materialization cells before a stack-entry helper rewrite is
  attempted. Ordinary function-argument stores are tracked separately as
  `valueAwareCallArgumentStore*`: those cells are already paid by the current
  register-entry ABI and may become removable only after a stack-entry function
  ABI proves that the argument expressions can stay in X/Y/Z/T through the call.

- Component split bridges and fallthrough-jump folds preserve entry state as
  well as numeric stack/X2 values. They do not cut an active mantissa/exponent,
  cross `В↑` lift inhibition, or replace the immediate predecessor of `.`,
  `/-/`, or `ВП`. A digit-to-direct-store fold retains its separately proved
  entry-closing exception. ROM counterexamples pin both wrong numeric output
  and wrong deeper-stack contents, even when visible X happens to match.
- Natural-target component traces treat typed `K /` (`0x29`, `ЕГГ0Г`) as a
  stop, not as ordinary fallthrough into the next helper. Terminal errors close
  a movable component. Resumable errors retain their physical padding cell and
  the authoritative CFG's per-caller continuation after that skipped cell;
  raw or unknown stop dispositions remain ineligible. ROM regressions cover
  two suspended call frames, entered values, stack/X1/X2 and the skipped store.
- `split-bridge-donor-reuse` is a zero-cell variant of the generic natural-target
  fallthrough split. If the final CFG already contains a separately addressed,
  one-cell `К БП Rn` component whose sole proved command target is exactly the
  suffix required by a split through the same selector, the solver moves that
  command identity and its labels to the split boundary instead of synthesizing
  another cell. The donor cannot be the main/empty-return entry or another
  constrained placement. External entries and return-stack continuations are
  allowed only because the original command identity is retained and retargeted
  to its new address. Both the original and rewritten traces canonicalize the
  same transparent jump; final CFG, command identity, stack/X2, return-stack,
  indirect-memory, preload, and size accounting proofs are then repeated. No
  opcode with fallthrough and no merely numerically equal target is eligible.
  A common, non-raw direct store immediately after a digit is a proved local
  exception: it consumes the same X and closes entry itself. Split insertion
  and jump removal share that predicate. Rejected boundaries are checked
  before cloning layout components; candidate order and search limits do not
  change.

- `fallthrough-jump-component-fold` is a generic final-layout block-chaining
  transform. When an ordinary `БП <target>` pair terminates one movable
  fallthrough component and its target is the root of another, the layout
  solver may place the target component immediately after the source and erase
  both jump cells. Candidate search evaluates each direct jump in its own
  transaction and temporarily excludes that pair from competing one-cell
  selector lowering: this lets the final size proof choose a two-cell fold over
  a locally attractive selector rewrite. The same proof also runs once on the
  selected final artifact without requiring any selector rewrite at all;
  changed compiler-owned preloads cause the setup program to be regenerated.
  Unrelated direct flows remain eligible for normal shortening. Raw commands,
  labelled jump/operand cells, main-entry
  targets, external entries, return continuations, and directly or indirectly
  addressable jump cells fail closed. The source trace treats the erased `БП`
  as a transparent alias of its target; the rewritten artifact is accepted only
  after exact CFG, return-stack, stack/X2, indirect-memory, selector-preload,
  address-retargeting, and size-accounting proofs. The rule depends only on
  control-flow identities and component geometry, not source functions or game
  names.

- `projected-terminal-layout-tiebreak` is a post-layout selection rule, not a
  source-pattern recognizer. Current executable-cell count remains the primary
  ordering key for natural-target component layouts. Only when two fully
  verified candidates have equal size does the compiler run the existing
  terminal/cyclic verifier as a projection and prefer the candidate with the
  smaller independently proved projected artifact. Equal projections retain
  the earlier layout, so this lookahead cannot exchange size for a speculative
  runtime or geometry preference. The selected artifact is still rechecked and
  transformed by the ordinary downstream terminal/cyclic pass.
- `empty-return-startup-component-transaction` composes physical-00 startup
  normalization with generic fallthrough-closed component layout when the
  standalone startup rewrite would shift a pre-existing indirect-flow target.
  Every such command identity becomes an exact-address constraint at its
  original physical address. Stable preloaded targets use the generic required
  selector-anchor solver, including its ordinary split/trampoline search;
  only targets without such a selector use a raw absolute constraint. The
  corresponding delivered preload must remain byte-for-byte unchanged. A
  typed source/target/final-address reconciliation
  contract permits that preload to disagree only with the temporary geometry;
  it must decode to the contracted identity in the final artifact. The shifted
  intermediate graph is structural only and is never published as a proved
  program. The candidate is admitted only
  after component layout rebuilds the final authoritative CFG and repeats its
  command-identity, external-entry, complete return-stack, stack/X2, indirect
  memory, data-projection, exact-address, and final-size proofs. A size-neutral
  result may participate only when the ordinary terminal/cyclic verifier proves
  an immediate downstream reduction. Inside this transaction the generic
  component solver may also spend at most two temporary cells on its existing
  indirect split bridges, but only after the ordinary zero-growth search failed
  and an independent terminal/cyclic projection of the original proved artifact
  established the repayment budget. The bridge budget cannot exceed that proved
  saving minus one final cell. Such a larger intermediate artifact is never
  exposed: the same terminal/cyclic verifier must immediately remove enough cells
  to make the final artifact smaller than the transaction input, or the entire
  candidate is discarded. The final CFG and fixed selector preloads are checked
  again after that repayment. No source name, constant spelling, game, or
  function is recognized.
  Startup normalization considers all direct `БП 00` edges atomically because
  the one-cell `В/О@00` cost is shared. Reachable edges qualify only when every
  authoritative execution state has an empty return stack. An edge absent from
  the complete authoritative CFG may also qualify as dead code, but the input
  CFG is first rebuilt byte-for-byte and the final CFG must prove that relocation
  introduced no path to it. This lets two independently safe edges save one cell
  where either rewrite alone would be size-neutral.
- `empty-return-tail-call-fusion` is a final-layout continuation rule applied
  inside the same physical-00 transaction. A direct or one-cell indirect call
  immediately followed by a qualifying `БП 00` becomes the corresponding tail
  jump, and the now-private continuation command is removed. Every reachable
  call state must have an empty return stack. The continuation must have no
  independent direct, indirect, external, or resumable-return entry, and the
  rewritten authoritative CFG must retain the same reachability class and
  empty-stack state at the call identity. A label between the physical cells
  is harmless only when these identity checks prove it unreferenced. The rule
  uses opcode/CFG/return-stack facts only; it does not inspect source names,
  helper names, constants, or application structure.
- `empty-return-main-edge-compaction` is the corresponding post-layout rule
  for an artifact that already has the proved empty-return trampoline
  `В/О@00 -> 01`. A direct `БП 01` becomes one `В/О` only when every complete
  authoritative execution state at that command has an empty return stack (or
  the command is absent from the complete CFG). The transaction removes only
  the direct operand cell, preserves the identity of the original command at
  physical `01`, and rebuilds direct and indirect targets, external entries,
  all return-stack states, stack/X2 state, indirect-memory facts, and setup
  preloads. It runs again after absolute/dark component layout so the two
  independent size reductions compose. No source, procedure, constant, or
  application pattern is recognized.
  The adjusted `argStoreNet` in the corpus script is therefore a pre-entry-cost
  proof target, not an enabled size win. For stack-inputs that cross nested
  helper calls, the report also records depth-aware callee stack survival
  (`valueAwareCallPreservationCalleeStackSurvival` and
  `valueAwareCalleeAbiNaturalPreservedSlotsByCallee`), distinguishing helpers
  that merely consume the working top of stack from helpers that destroy every
  caller value. It also reports the minimum restore-to-X cost for each naturally
  preserved slot
  (`valueAwareCalleeAbiNaturalPreservedSlotRestoreCellsByCallee` and
  `valueAwareCalleeAbiNaturalPreserveMinRestoreCellsByCallee`), so a surviving
  deep stack value is not mistaken for a free X argument. The conservative
  first-use coverage fields
  (`valueAwareCalleeAbiNaturalFirstRecallCoverage*`) count only the first recall
  that a naturally preserved slot could replace at each nested call site before
  a stronger layout proof exists. This is proof evidence for the scheduler; cost
  reduction still needs a call-site layout proof that maps a requested input
  onto the surviving slot. A
  stack-mutating callee now exposes both the diagnostic mutation surface
  (`valueAwareCalleeAbiMutationSurface*`) and a proof-oriented lower bound
  (`valueAwareCalleeAbiOverheadLowerBound*`): if even one shared
  stack-preserving entry or restore cell would consume the remaining net saving,
  the opportunity is ranked as non-positive until more stack-input savings are
  found, rather than treating the number of mutating opcodes as the ABI cost.
  The `abiBlockers` array reports cases where such a stack-resident caller
  already exists, but the shared helper only has a register-entry ABI; those rows
  identify the source expression, line, materialization cost of the safe fallback,
  the number of candidate stack-entry call sites currently observed, the
  estimated shared entry-body overhead, break-even call-site count, and the
  required compiler action (`stack-argument-helper-entry`) without silently
  treating the current byte count as a complete value-scheduler win. Matching
  helper ABI blockers are aggregated by helper expression and stack temp set, so
  a shared stack-entry body is amortized across all observed call sites before
  the blocker is ranked as a positive or negative size opportunity. For a helper
  that must keep its existing register-entry callers, the overhead includes both
  the stack-entry prologue and the branch needed to share the ordinary helper
  tail; a two-argument `cell_mask` helper therefore needs three stack-entry call
  sites before the entry-body cost is net-positive.
  Callee-hole region candidates are retained even when their skeleton pass
  emits no rewrite. Their details separate the current globally-free stable
  selector policy from the missing stack-value proof: a mutating `R0..R6`
  selector may reach the right leaf but leaves its pre-increment/decrement
  charge in live `X`, so it is eligible only after proving that entry `X` dies
  before observation or that the charge is stack-neutral.
  Opportunity rows include a structural
  `blockerKind` (for example `data-arithmetic`,
  `indirect-address-control-use`, `missing-proof`, or `nonwinning-candidate`)
  so blocked savings can be grouped by the proof gap instead of reading
  free-form rejection text. The companion `spills` array aggregates direct
  register `recall name`, `set name`, and `read name` store costs by state name,
  giving the value-aware scheduler a concrete spill ranking. The companion
  `blockers` array aggregates only positive-savings rejected opportunities by
  `blockerKind`; `bestReason` carries the largest local proof gap in that
  blocker class, and `potentialSavings` is a prioritization signal across
  alternative candidates, not a claim that all savings are independently
  additive. Whole-program candidate-search and layout alternatives carry
  `savingsAggregation=alternative-candidate`, so summaries count the best
  saving in that alternative group instead of summing mutually exclusive
  rejected candidates. The companion `nextActions` array aggregates positive-savings
  opportunities, plus explicitly marked stalled nonpositive follow-up work, by
  structured `requiredAction`, `layoutAction`,
  `safeSavingsAction`, `candidateDiscoveryAction`, and `costModelAction` details, so
  the report can rank concrete compiler-side moves such as preserving
  fractional erasure before arithmetic, relayout/code-data-overlay work, or
  broadening candidate discovery beyond already-existing flow targets, or
  implementing a stack-argument helper entry once the entry-body cost model says
  it is net-positive,
  instead of leaving them buried inside free-form rejection text.
  For corpus-level prioritization, run
  `node scripts/size-opportunity-report.cjs --compiler native/build/mkpro-native`.
  The script reuses compiler JSON rather than reimplementing optimizer logic:
  it groups positive and stalled `nextActions`, helper register-traffic
  opportunities, and their plan/cost-model statuses across `examples/*.mkpro`,
  so pass work can be chosen from current
  measured signals instead of one-off `explain` output.
  Dead-integer fractional-selector blockers append the same
  actionable selector/layout hints to `reason` and expose them as structured
  JSON under `details` / `bestDetails`: `consumerAddress` identifies the final
  data consumer that would observe the retuned integer part, `selectorTarget`
  is the address target packed into the preload, and `naturalTarget` is the
  recovery-free target naturally encoded by the fractional literal. A
  `recoveryFreeLayout=natural-target` hint means the proof is correctly
  rejecting data arithmetic today; a future layout/selector pass would need to
  align the flow target to the natural fractional target instead of weakening
  the proof. The same `details` map classifies the dead integer component:
  `integerPartStatus=live-before-fractional-erase` means the retuned integer
  would still be present at the blocked consumer, `selectorDataUse` names that
  consumer class, `proofDisposition=not-proof-only` marks true data arithmetic
  cases where safety cannot be fixed by widening the proof alone, and
  `requiredAction` names the next compiler-side move, such as keeping the
  fractional erase before data arithmetic or proving a final indirect-target
  artifact for address-only use. When a recovery-free selector could avoid the
  unsafe integer component by using the literal's natural target,
  `safeSavingsAction=align-selector-flow-to-natural-target`,
  `safeSelectorStrategy=recovery-free-natural-fractional-selector`, and
  `safeSelectorTarget` name that concrete layout/proof path. `safeSelectorCandidateStatus`
  and `safeSelectorCandidateAction` then say whether candidate search can reuse an existing
  natural-target flow or needs new layout / code-data-overlay work before that safe selector
  can be generated. `candidateDiscoveryScope`, `candidateDiscoveryStatus`, and
  `candidateDiscoveryAction` say whether the current selector plan discovery
  was limited to existing direct-flow targets and which general candidate
  generator work is needed before a missing natural target can be tried.
  `currentNaturalTargetFlowCount` /
  `currentNaturalTargetStableFlowCount` and the matching
  `currentSelectorTarget*` fields count direct-flow references to those targets
  in the current selected listing. `layoutDisposition` / `layoutAction` then say
  whether a recovery-free natural-target plan can reuse an existing flow target
  or needs a real relayout / code-data overlay move. The matching
  `currentNaturalTargetOccupant` / `currentSelectorTargetOccupant` fields name
  the current listing cell at each target, and `current*OccupantKind`
  classifies it as `instruction`, `address-operand`, `address-taking-opcode`,
  `stop`, `return`, or `none`. `layoutConflictKind` summarizes the next layout
  direction: `code-data-overlay-candidate` means the natural target currently
  lands on an address byte, while `occupied-target-cell` means ordinary relayout
  is needed before the recovery-free selector can be safe. For address-byte
  conflicts, `current*OperandExecutable`, `current*OperandOwner`,
  `current*NextOccupant`, and `current*OverlayCompatibility` expose the local
  overlay shape: whether the byte already executes the next command's opcode,
  can use a formal-address alias for that next opcode, or is still blocked by
  an opcode mismatch. `current*OperandFlowTarget` names the branch target that
  the address byte currently preserves, while `current*NextExecutable`,
  `current*OverlayBlocker`, and `current*OverlayAction` distinguish a reusable
  existing `address-code-overlay` shape from cases where moving the desired
  opcode into that byte would retarget the owner branch and therefore needs a
  broader relayout.
- X2-blocker taxonomy. Residual `recall->restore` leftovers are classified by
  blocker: `x2`, `stack`, `stack+x2`, `visible-x`, `x2-proof`, `no-proof`,
  `no-plan`, or `other`. `visible-x` means the recall is still needed to load the
  visible X value; `x2-proof` means visible X is proved but the hidden X2 sync is
  not. Actionable hidden-X2 proof gaps are `x2`, `x2-proof`, and `stack+x2`;
  `visible-x`, display-sensitive, and stack-only rows are non-actionable audit
  leftovers. Direct address bytes are decoded before the local CFG checks, so
  `БП`/`ПП`/`F x?0`/`F Lx` targets are classified through the same address-cell
  model as the optimizer. (The standalone TypeScript X2 audit tool that produced
  this report has been removed; the same `report.optimizer` fields are emitted by
  the native compiler.)
- The shared X2/register/value data-flow graph follows both label targets and
  numeric direct targets. This matters after layout, where direct `БП`, `ПП`,
  and conditional address bytes are ordinary numeric MK-61 cells rather than
  source labels. Terminal `С/П` stops are no-fallthrough graph exits; resumable
  stops such as input/show/pause/ask keep a fallthrough edge but reset visible
  X/X2 facts.

- Final address/code overlays use a shared exact byte-image view for CFG,
  selector-value flow, and indirect-transfer relocation. The executable operand
  is encoded from its final symbolic/numeric target and validated formal alias;
  numeric address 52 therefore executes opcode `0x52`, not decimal opcode 52.
  Command identities and operand ownership remain unchanged. Missing targets,
  inconsistent aliases, unknown opcode effects, and over-window logical images
  fail closed; an `exec` marker never supplies a guessed instruction.
  The same byte view is used when refreshing relocated selector annotations,
  including targets that now enter an operand rather than an ordinary Op item.
  No-return obligations use the authoritative execution graph with exact
  nested frames, formal entry counters and resumptions. A resumable `С/П` is
  not a terminal exit, and a DFS back edge cannot establish that a callee never
  returns. An unresolved graph conservatively prevents the overlay.

## 3) Capability families (what the optimizer is able to report)

Below are the public capability IDs from `report.optimizer.capabilities`.
Do not read every ID as a separate optimization mechanism: the public names are
leaf-level report markers, and several markers are different entry points into
the same generalized lowering strategy.

- `branch-removal` — removes an unnecessary branch when the needed value can be computed without a separate branch path.
- `arithmetic-if-select` — emits selected values through arithmetic formulas instead of `if/else`.
- `arithmetic-if-update` — performs conditional assignment in one path instead of two branches.
- `arithmetic-if-extrema` — replaces branching for `max/min` with a short arithmetic form.
- `zero-condition-test` — shortens checks such as `== 0` to a cheaper machine pattern.
- `dispatch-compare-chain` — compresses long compare-and-branch chains.
- `computed-dispatch` — lowers eligible exhaustive multi-way `match` dispatch to a single computed indirect jump using a solved affine formula (`op(scale*x + offset)`) after post-layout address resolution.
- `indirect-flow` — enables indirect jumps/dispatch when preconditions are proven.
- `stable-indirect-flow` uses the shared post-layout charged-selector rewrite: exact runtime values, complete control flow, and command-identity transport are required before deleting an operand. A forward numeric selector with no retargetable charge is not enough.
- `indirect-memory-table` — replaces a direct register access with a same-width indirect access through an already charged stable selector. A cheap local scan only locates candidates; the shared execution-state value proof must confirm the exact selector and value-preserving write-back. Selector and accessed logical-register identities remain separate. Stores and recalls end numeric entry; labels do not manufacture a new hardware entry buffer.
- `tail-call-lowering` — lowers tail calls to a shorter jump-based form instead of a full call frame. Shared return rewrites use CFG-derived frame ownership rather than linear procedure ranges. A jump into a shared tail retains its caller's ownership; a nested call's returns belong to its own frame. Every owner of a changed return must have the same proved continuation, with no main/empty-stack entry, raw/manual barrier, or unresolved materialized transfer. Planned return replacements participate in the same transaction: ordinary tail-call lowering cannot erase a return already assigned a new continuation, directly or through a return label. An unchanged immediate return uses the shorter ordinary tail call instead of an extra jump-to-return.
- `call-continuation-composition` — when every direct call of a procedure is immediately followed by a call of the same second procedure, removes those continuation calls and redirects every ordinary return of the first procedure into one tail jump to the second. The pass is independent of procedure names and source expressions, rejects mixed continuations, recursion, external body entries, raw/manual barriers, stops, unknown indirect flow, and cross-region exits, and commits only when lowering the rewritten IR uses fewer MK-61 cells.
- `shared-fallthrough-call-entry` shares register loads, stores and bitwise AND/OR/XOR updates before symbolic calls, tail jumps and physical fallthrough. Callers that do not require the update keep the original entry; their guards are not merged. Every moved logical operation needs ordinary operands and an ordinary result, not just identical opcodes. The pass checks closed numeric entry, hidden X2 on both sides of the transfer, incoming edges and return depth. Existing indirect destinations and manual-entry commands must retain their physical addresses.
- `vo-return-body-reorder` — candidate to move a subroutine return body so a `ПП/В/О` pair can collapse when layout allows.
- `return-zero-jump` — rewrites `return` as a short jump via cell `0`.
- `return-trampoline` — routes branches to an existing `В/О` in cell `00` through one-cell indirect flow.
- `fl-decrement-branch` — compresses “decrement-and-jump” pattern into one block.
- `super-dark-dispatch` — uses FA..FF routing mode where a valid layout exists.
- `r0-alias-indirect` — allows R0 to be used as an indirect pointer when semantics stay safe.
- `r0-fractional-sentinel` — applies a fractional sentinel in R0 for a shorter jump path.
- `negative-zero-threshold-selector` — replaces range checks with a short threshold test.
- `x2-display-register` — saves cells/instructions in display by enabling X2 mode.
- `vp-fraction-restore` — restores VP quickly after arithmetic using a short path.
- `hex-mantissa-arithmetic` — simplifies arithmetic on hexadecimal mantissas.
- `fractional-indirect-addressing` — enables indirect memory/flow selectors that deliberately rely on MK-61 fractional-address behavior.
- `indirect-selector-integer-part-reuse` — reuses the integer-part side effect of a proved fractional indirect-memory selector and removes a redundant `К [x]`.
- `destructive-selector-operand-order` — schedules fractional uses of a packed selector before a commutative operand that will indirectly address through `int(selector)`.
- `error-stop-idiom` — compacts the common `error + stop` path.
- `kmax-zero-through` — optimizes `kmax` pattern by passing through zero and finishing immediately.
- `kzn-double` — applies `К ЗН` as a one-cell equivalent in specific doubling/sign-digit cases when the shape is proven safe on the exact MK-61 arithmetic profile.
- `kor-digit-test` — compresses digit-kind testing into a single check.
- `constants-dual-use` — reuses one computed constant result in two places.
- `packed-position-type` — packs position type state, reducing support code.
- `address-constant-overlay` — overlays one constant address on another without extra cells; `address-code-overlay` is the executable-byte form.
- `cyclic-address-layout` — reorders address layout so jumps become shorter.
- `dark-entry-layout` — re-layouts entry points to enable dark-entry transitions.
- Atomic dark-side suffix placement is evaluated for the best-ranked finalized overflow artifact regardless of which lowering flags produced it. The bounded search may place any proved straight-line helper so its last body command occupies physical `47`, add or reuse `В/О` at physical `00`, and erase the helper's explicit return at `48`; exact direct/indirect target identity, runtime selector rebinding, return-stack, stack, and X2 proofs remain mandatory, and an ordinary sibling is retained whenever the transaction does not reduce size.
- `liveness-analysis` — analyzes live values and removes unnecessary storage.
- `interprocedural-value-propagation` — propagates known values across procedures.
- `interprocedural-dead-store` — removes writes that are never read even after call expansion.
- `dead-store-elimination` — removes unnecessary `store`/`recall` when not used.
- `last-x-reuse` — avoids rewriting X when the needed value is already there,
  while respecting real label entry points, `.`/`/-/`/`ВП` X2-sync boundaries, and
  downstream stack consumers.
- `flow-x-reuse` — avoids recalls when all CFG predecessors already carry the same register value in X, or the same concrete decimal value proved through X2 register-memory/preload metadata, with the same X2-sync and downstream stack-lift guards.
- `branch-target-x-reuse` — avoids the first recall in a branch target when the source branch still preserves that value in X, or the target-entry value proof shows the same decimal/structural shape is already visible, and the target has no other entry, including counted-loop targets for non-counter registers and labels separated by `С/П`. X2-sensitive target checks use the source branch's projected jump-edge value state, so the pass does not lose a unique-entry proof to unrelated global target joins, unless that recall supplies the target-side X2 sync or a stack lift that reaches a downstream consumer through direct call returns and no kept branch-path producer already supplied the same value in `Y`.
- `constant-folding` removes standalone arithmetic identities (`0 +`, `1 *`).
  A trailing digit of a longer literal or exponent is not a new operand.
  The pass also skips unknown and stack-lift-inhibiting entry contexts.
- `selector-preserving-shared-calls` compares the ordinary layout with an
  outlined layout that prefers free R4..R6 for direct data recalls. This
  leaves stable selectors available for repeated indirect calls. Explicit
  assignments and fractional selectors keep their original policy. Generated
  neighbor offsets compete for preloads by magnitude and frequency, just like
  source literals. The final listing, not the number of preloads, decides.
- `shared-fallthrough-tail` compares the code before a forward jump with
  the linear predecessor of the same join, including adjacent labels. A
  common suffix from a recall through a store can reuse the existing jump.
  Calls must have the same symbolic destination and ABI. Interior labels,
  raw operations, computed control transfers and protected entries block
  the rewrite. The ordinary layout competes against the complete result.
- `branch-y-payload-forwarding` can reuse a temporary with later readers if
  matched-call liveness proves that its current definition dies at the join.
  A read in a caller before the next write still requires materialization.
- `indexed-branch-payload` replaces two mutually exclusive updates using
  the same commutative operator with one indexed read/modify/write. The
  zero and nonzero destinations are physical register indices. With
  `b = abs(sign(guard))`, a bounded search executes up to three cells on
  both possible inputs. Each candidate must preserve the stack below the
  predicate and yield distinct legal register indices on the target.
  The shortest sequence for each pair wins, then the cheaper ROM time.
  The allocator tries the resulting pairs rather than a fixed register list.
  A fresh non-incrementing selector must survive
  the independent stack-through call. Both indirect operations carry the
  full target set. Recoloring, setup and final layout compete with the
  original branches; an incompatible counter allocation can lose.
- `overwritten-payload-guard` drops the caller's guard save and rotation
  only for a fresh argument followed by a proved stack-through call and
  an indexed update whose continuation replaces the stack before use.
  A multi-digit literal counts once. Arithmetic, stops, jumps and manual
  entries block the fresh-push proof.
- `bounded-indicator` shortens `abs(sign(x))` using independent proofs
  of nonnegativity and an integral range contained in [-1, 1]. For a
  scalar recurrence the setup seed and every write must preserve the
  proposed interval. Decimal endpoints round outwards at each operation.
  In particular, `frac` of a value with an integer part has at most seven
  fractional digits. Without that proof twice the fraction may round to
  2 before truncation, so the sign operation is still required.
- With exact terminal analysis, `tail-branch-inversion` can replace a
  guarded return with the complementary branch to another plain return.
  It keeps fallthrough aliases and checks X2 as well as the relocation
  of all matched call/return paths. A separately entered return stays put.
- `return-suffix-gadget` may give a retained stack-only return body
  multiple entry labels. Only read-only target ranges may overlap.
  If the new matched-call graph cannot be proved, including the five-frame
  hardware limit, it retries with disjoint entries.
- Decimal digit envelopes bound each digit of nonnegative integer state
  independently. Source-level calls bind arguments to parameters and join
  return values together with the scalar writes on each exit. Early exits
  do not reach the suffix. This proof does not depend on the machine ABI.
  A branch joins digit maxima; a loop must reach a fixed point, widening
  growing values to unknown before rechecking the backedge if needed.
  Unknown writes, unsupported effects and an exhausted proof budget
  cannot establish a bound. The following reductions use facts valid at
  every write, including the setup seed:
  - `integer-permutation-source` skips truncation before digit extraction
    when all values of the source are already integers.
  - `divmod-scale-cancellation` cancels a deferred power-of-ten multiply
    against a decimal divisor. The fractional remainder is still scaled by
    the original divisor. The smaller divisor can be read directly or formed
    by squaring a preloaded power of ten. Quotient order is preserved;
    independent remainder stores are paired by dividend and divisor, not
    position. Every dividend needs a distinct home and exactly one matching
    store. A deferred reader of another dividend blocks early overwrite.
  - `carry-free-quotient-sum` truncates a sum of quotients just once if
    their common divisor is a power of ten, the combined numerator fits
    the eight-digit mantissa, and the sum of remainder bounds is strictly
    below the divisor. Equality would contribute an unwanted whole unit.
  - `neutral-call-if-conversion` partitions a decision tree by the sign of
    one unmodified scalar. For independent self-updates through pure binary
    functions, it synthesizes small argument expressions from the sign or
    one saved argument. An omitted call is legal only if its replacement
    returns the input unchanged for **every** value in the digit envelope.
    The proof checks all three paths, including zero, with exact integer
    operations and at most 4096 states per envelope. Unknown ranges, effects,
    overlapping writes or a missing proof keep the original branches.
    The emitter uses the function's normal stack entry and can reuse a
    selector after its indirect update has finished.
- `running-frame-stack-pair` keeps the seven anchored body cells and the
  leading glyph on the calculator stack instead of spilling each to memory.
  A literal layer must admit the same decimal AND or OR mask on every
  reachable prior nibble. A position in `0..8` gives the exact body scale
  `frac(10^(1-p))`: position zero is invisible, one updates only the leader.
  The order is literal or a proved positive two-digit-or-smaller counter.
  Enter commits the body to X2 before order entry; the final rotations
  account for the old body retained by the bitwise instruction. Unproved
  positions, effectful layers and general replacements keep the register path.
- `deferred-temporary-allocation` keeps the constrained loop counter but
  allocates the other frame temporaries only if stack scheduling fails.
  The two body words of a proved layer partition participate in ordinary
  literal ranking. Unreachable formals pass through dead-state analysis;
  an inline argument can stay unallocated only with a unique owner and
  the same first-use-in-X proof used by the emitter.
  `deferred-temporary-selectors` also tries using the freed registers
  for indirect branches and calls. Both variants compete with the original
  register map on final code size, subject to the normal proof checks.
- `neutral-frame-mask-anchor` searches the decimal anchor digits for a
  bitwise overlay. Positions 2 through 8 update the same nibble for every
  anchor. For a clipped or leading position, a two-digit mask can spill
  into the first body nibble. Omit the fractional-part operation only
  when that spill is an identity for every reachable prior value.
  A spliced leading glyph can also use the second mantissa digit of
  `F pi` instead of entering a two-digit seed for the complement.
- `late-accumulator-load` starts a pure scalar chain at the preceding
  assignment and delays the accumulator until the last commutative
  operation. Only literal siblings of additions and multiplications can
  change sides; grouping and noncommutative operations are preserved.
- `guarded-argument-staging` prepares the two literal alternatives in
  a private formal parameter as the corresponding short-circuit guards
  run. The slot must have a unique owner and no outside readers.
  `staged-argument-elision` removes the redundant argument transfer only
  when every original call site participates, including the census of
  calls from expressions. The arithmetic selector remains a competing
  implementation.
- Flow-sensitive integer analysis propagates `min` and `max` by selecting
  the two lower and the two upper endpoints. For `min0` and `max0`, either
  zero operand forces zero on the ROM. Select the nonzero extrema separately
  and include zero whenever either range admits it. Both inputs must have
  known integral ranges; narrowing cannot restore lost decimal precision
  or certify an uncertain zero sign.
- `integer-successor-compare` uses the just-written scalar in X to test
  `x >= k + 1` instead of `x > k` (and `x < k + 1` instead of `x <= k`).
  Require a proved integer range, exact eight-digit differences, a positive
  threshold and no extra digit in the successor. Leave clamps intact.
- `staged-threshold-offset` moves the integer pivot of a fractional
  tie-break into the literal arguments of a private entry comparison.
  For example, `f - c < i - k` becomes `f < i - (k - c)`. The opposite
  ordering uses `(k + c) - i`. The fraction stays untouched. Require a
  single read, complete call coverage and exact representation of each
  shifted cut and every possible integer distance. One failed proof
  preserves the original representation at *all* call sites.
- When a bounded step copies the proposal back into the original scalar,
  write the new value there first. Keep the reverse copy until dead-state
  elimination proves that no other consumer needs the proposal.
- `finite-return-arithmetic` considers small, pure integer decision trees
  alongside decimal table packing. Over the proved all-call input domain
  it searches shifted linear and squared terms, a decimal multiplier, an
  optional truncation and a signed output offset. Input and output shifts
  are limited to one digit. For each nonnegative term `t`, desired group
  `y` and decimal scale `S`, intersect the integer constraints
  `y*S <= t*M < (y+1)*S` on the multiplier numerator `M`. A candidate
  must fit the eight-digit mantissa at every intermediate step, preserve
  canonical zero, and pay for both inline and preloaded literals.
  Unproved or unprofitable cases keep the existing lowering.
- `reflected-capped-update` combines a scalar difference and an adjacent
  upper bound. For example, `v += a - b; v = min(v, k)` can become
  `v = -max((b - a) - v, -k)`. The range analysis records both sides
  of compound assignments before expression substitution. Require exact
  integer bounds, positive incoming value and limit, and pure operands.
  No intervening read is bypassed. Raw extrema keep their raw semantics.
- `constant-expression-pool` moves a closed, angle-independent expression
  into setup and recalls its word from an unused standard register. It
  considers a numeric literal or pi followed by pure unary operations.
  The generated setup recipe must reproduce the original opcodes exactly;
  no host arithmetic approximates the result. Prove convergence of the
  full stack, X1 and X2 both at program entry and after the replacement.
  A compiler-fixed schedule may substitute the complete expression but
  retains its ordering and protection. Opaque raw code blocks pooling.
  By default only oversized programs trade setup space for main cells.
- `guarded-stack-operand-forwarding` traces Y backwards from a recall
  through the exact symbolic CFG. The incoming paths may store different
  values and compute guards of different depths. If each path carries its
  stored value in Y, exchange X/Y instead of reloading. Remove the stores
  only if the replacement makes every one dead. Prove convergence of
  Z/T and both last-X values on the continuations. A compiler-owned fixed
  schedule can be analysed instruction by instruction but never reordered;
  untyped raw code, manual entry and resumable errors block this pass.
  For exact staged thresholds, compute the signed integer distance with
  the private argument first, before combining it with the fractional key.
- `stack-carried-saved-operand` replaces a store/reload pair with an
  Enter lift when the intervening expression is stack-balanced and fits
  above the saved operand. The join must commute or explicitly swap its
  operands, overwrite the temporary, and prove that any differences in
  Y/Z/T, last-X and hidden X2 cannot reach an observation.
- `dead-terminal-jump` removes a final unconditional transfer after a
  compiler-owned terminal error when no other edge can enter that suffix.
  The prefix keeps its physical addresses. Resumable errors, manual entry,
  numeric targets and unknown control flow are excluded.
- `bounded-unit-step` replaces two clamps and a displacement subtraction
  when a loop-invariant range proof keeps the old value in [L, H] and the
  proposed step is integral and in [-1, 1]. A literal step of `+1` needs
  only `sign(H - old)` and a step of `-1` needs only `sign(L - old)`.
  For a variable step, only the two overshoots make
  `(old + step - L + 1) / (H - L + 2)` integral. The divisor must give exact
  decimal arithmetic across the whole interval. The step is evaluated once.
- `guarded-call-selection` joins mutually exclusive calls of one procedure
  with fixed-point arguments. The second guard stays short-circuited. A
  proved integer selector chooses between the two exact argument values.
- `fractional-tie-break` compares a residual in (-1, 1) with the signed
  distance from an integer pivot. The fractional comparison decides only
  ties. Keep the two keys separate to avoid rounding a near-tie after adding
  the integer part. All reaching calls must prove the fractional bounds.
- `finite-return-table` evaluates pure scalar decision trees over the proved
  union of every integral call domain. Biasing by the smallest return value
  permits signed data. Each result gets a fixed-width decimal slot; the
  whole table must fit eight digits. An integral power of ten shifts the
  selected slot into the fractional part without rounding. Unknown sites,
  effects, uncertain zero signs at ordered tests and unprofitable tables
  leave the original function alone.
- `running-frame-order-domain` uses all paths to the display, including loop
  backedges. Intermediate counter overshoot is distinct from a value that
  reaches a frame. A bounded real sample supplies an integral range only
  after truncation. `running-frame-position-forwarding` keeps a literal
  overlay's position in X, accounting for the subtraction in the upper
  clip. Off-screen positions must not round into the last visible digit.
- `running-frame-plane-selection` evaluates an ordered prefix of display
  layers over the entire finite domain of one field (at most 32 values).
  Each side of an equality or threshold test must have one constant
  seven-cell body. Its first cell must be a constant or the selector itself.
  Only exact, side-effect-free expressions may be folded; clipped glyphs
  remain unevaluated. Later overlays use the union of possible nibbles
  from both planes when choosing a bit mask. If no preloaded word is
  available, normal painting remains available. A position register can
  double as the order counter when the position and a computed body glyph
  are never live at the same time.
- With exact terminal reachability, `jump-thread` can redirect the taken
  edge of an FL loop through an ordinary symbolic jump. Its counter and exit
  edge stay intact; only the CFG pass may remove an unreachable trampoline.
- `cse-display-block` — merges identical display logic blocks.
- `jump-thread` — rewires jump chains into one direct jump path.
- `conditional-branch-trampoline` — retargets a conditional through a later identical conditional with the same destination when a size-rescue layout candidate enables it, exposing middle-entry addresses for selector packing without changing the final branch target.
- `jump-to-next-threading` — removes intermediate jumps to the next label.
- `dead-code-after-halt` keeps conservative stop-continuation geometry.
  Typed manual-input anchors and raw NOP cells are preserved as local roots,
  without freezing unrelated unreachable symbolic blocks. Arbitrary raw code,
  encoded numeric/indirect targets and error padding remain guarded. Typed
  symbolic indirect targets may relocate before their selector words are bound;
  numeric or formal target facts cannot. Physical address 01 stays reachable
  when an empty-stack return may occur.
  `exact-terminal-unreachable-code` independently removes unreachable symbolic
  IR using the exact stop/return CFG, including typed terminal `ЕГГ0Г`.
  Size-rescue search regenerates this alternative from the finalized incumbent
  and accepts it only after complete layout and the final proof gate; local
  deletion alone may forfeit a larger address/code saving.
  Called helpers and resumable prompt continuations survive. Raw/manual
  anchors, numeric/indirect geometry and resumable error padding remain
  outside this erasure pass. Compiler and ROM tests cover full X/Y/Z/T,
  physical last-X, hidden X2, live returns and distinct option cache keys.
- Stable-register value flow follows labelled resume edges, including the skipped
  cell after a resumable error, rather than guessing the preceding instruction.
  Register charges stay separate for distinct caller return contexts; keyboard
  input invalidates X and number-entry state, not unrelated registers.
  Ordinary/error resume and manual-entry roots require exact typed predecessors
  and physical/formal return frames. Compiler-analysis and ROM tests cover
  repeated calls, error padding, overwritten input registers and malformed roots.
- `register-coalesce` — merges separate temporary cells when lifetime ranges do not overlap.
- `duplicate-failure-tail-merge` — merges identical error/failure tail sequences, including adjacent or separated pause-only tails that display the incoming X value when the removed tail cannot be reached by fallthrough.
- `shared-terminal-tail` — jumps into an existing identical straight-line suffix that already ends in unconditional terminal flow.
- `shared-straight-line-helper` — extracts repeated non-terminal straight-line opcode bodies into one helper subroutine when the `ПП`/`В/О` cost is lower than duplicated inline code; a size-gated candidate extends this to bodies with direct `ПП` calls, and `multi-entry-straight-line-helper` can add internal entry labels for repeated suffixes of the same helper body. X2-restoring numeric-entry commands may be shared only when their restore context is wholly inside the helper body; helper calls/returns are not allowed to become the previous command for an adjacent digit/`.`/`/-/`/`ВП`.
- `arithmetic-if-pass` — a dedicated pass collecting all `arithmetic-if` opportunities.
- `redundant-prologue-elimination` — shares identical source-terminal display
  prologues only with exact CFG entries and unchanged numeric destinations.
  Resumable stops must remain distinct: equal display contents do not make two
  user resumes equivalent to one. Unknown stops, external entries into a
  removed suffix, manual anchors and role-bound cells also block the rewrite;
  unreferenced labels remain supported. A store-carried first operand needs
  the shared stack-lift/X2 proof before replacement by the head's recall.
  ROM regression tests compare state after every resume, not just the first
  displayed value.
- Display first-cell splices issue `ВП` once and append exponent digits to
  that open entry. Repeating `ВП` turns a restored all-zero mantissa into one;
  avoiding the duplicate preserves zero screens and saves one cell. This
  rule belongs to the typed display generator, not a global `ВП ВП` rewrite.
- `step-vs-run-verification` — chooses the more compact step/run verification form.
- `coord-list-scaled-decimal` — uses scaled coordinate lists for cheaper decimal handling.
- `dual-constant-sign-digit` — exposes dual-constant sign-digit intent coverage behind negative-zero threshold assumptions.
- `raw-display-5f` — selects a low-level rendering path using opcode `0x5F`.
- `super-number-deferred-normalization` — keeps extended super-number form when canonicalized normalization is not yet considered provably safe.
- `stack-resident-temps` — keeps short-lived temporaries on the X/Y/Z/T stack instead of spilling them to numbered registers when the stack-residency path is active.

Note:
- Internal compiler artifacts such as `#display-anchor`, `#display-literal-gap`, `neighbor_count`, and `line_count` are intentionally not listed as optimization IDs in this document.
- The method IDs listed in this reference are the ones emitted into `report.optimizations` / `report.optimizer`, while the values above are structural field/call labels used during lowering.

Capabilities can be `considered` and not active if no matching shape is found.

## 3a) Optimization-family generalization map

The optimizer intentionally keeps fine-grained names in `report.optimizations`
so explain/json output can be correlated with local source and IR shapes. For
implementation and tuning, many of those names fall into broader families:

- **Value residency and forwarding** — keeps already-available values in
  `X`/stack/known-zero locations instead of storing or recalling them again.
  Includes `last-x-reuse`, `flow-x-reuse`, `branch-target-x-reuse`,
  `condition-current-x-reuse`, `display-current-x-reuse`, `known-zero-reuse`,
  `zero-reuse`, `stack-resident-*`, and `z-stack-*`.
- **Stop/read/prompt fusion** — exploits the calculator stop contract where the
  displayed value and read input are already on the stack. The `show-` prefix
  in optimization names refers to `pause(...)` in MK-Pro source. Includes
  `show-read-fusion`, `show-read-stack-stop-risk-lowering`,
  `loop-carried-prompt-*`, `show-read-guarded-transfer`,
  `x-param-stack-stop-risk-*`, and `entered-current-x`.
- **Domain/error trap lowering** — turns terminal error guards into
  self-trapping opcodes on the value already in `X`. Includes
  `domain-error-guard`, `assign-zero-domain-guard`,
  `indexed-assign-zero-domain-guard`, `decrement-underflow-domain-guard`,
  `decrement-zero-domain-guard`, `error-stop`, and related literal stop paths.
  Explicit `ЕГГ0Г` opcodes pause with `PC = addr + 2`; the
  `resumable-error-skips-one-cell` emulator fact pins that continuing executes
  the cell after exactly one skipped physical padding cell. Terminal halts do
  not need that padding.
- **Counted-loop and decrement-counter lowering** — recognizes safe countdown
  forms and supplies the counter initial value from inline source, setup, or
  state normalization. Includes `state-init-counted-loop`,
  `setup-only-counted-loop-init`, `initialized-counted-while-loop`,
  `fl-decrement-zero-branch`, `fl-dead-flag-branch`, `indirect-incdec-counter`,
  `indirect-underflow-decrement`, and
  `r0-indirect-counter`. `counted-loop-unroll` is a separate strategy for
  small constant-trip loops.
- **Selector, indirect addressing, and hardware side-effect reuse** — plans
  selectors once, proves exact-machine behavior, and reuses destructive
  indirect side effects when legal. Includes `affine-indexed-selector-reuse`,
  `indexed-selector-cache`, `indirect-memory-alias-selector`,
  `fractional-indirect-addressing`, `indirect-selector-integer-part-reuse`,
  `destructive-selector-operand-order`, `computed-dispatch`,
  `stable-indirect-flow`,
  `preloaded-indirect-flow`, `runtime-indirect-call-flow`,
  `r0-fractional-sentinel`, and `super-dark-*`.
  A discarded indirect read still changes the physical stack. The borrowing
  proof propagates every later discarded read without forgetting older unequal
  Y/Z/T values and accepts only after full X/Y/Z/T/X1/X2 convergence. Stores,
  controls consuming unequal X, raw/manual commands and stops before convergence
  remain barriers; a dead source result alone never frees its aliased registers.
- **Helperization, shared bodies, and tail merging** — extracts or jumps into
  repeated byte sequences when the `ПП`/`В/О` or jump cost is lower than
  duplication. Includes `shared-terminal-tail`, `shared-straight-line-helper`,
  `shared-call-tail`, `return-suffix-gadget`, `duplicate-failure-tail-merge`,
  `expression-helper`, `near-any-helper`, `random-cell-helper`,
  `bit-mask-helper`, spatial helpers, display helpers, and show-sequence
  helpers.
- **Branch, dispatch, and residual normalization** — selects between
  branchless arithmetic, direct tests, residual reuse, compact dispatch, and
  branch-order variants. Includes `branch-removal`, `arithmetic-if-*`,
  `zero-condition-test`, `comparison-boundary-normalization`, `residual-*`,
  `dispatch-*`, `if-chain-dispatch-canonicalization`,
  `terminal-if-direct-branch`, and `if-branch-order-inversion`.
- **Mask, membership, spatial, and packed-grid reuse** — builds masks or
  coordinate-derived values once, then reuses them through scratch, stack, X2,
  or shared helpers. Includes `cell-membership-*`, `membership-mask-*`,
  `mask-stack-op-reuse`, `bit-mask-condition-helper`,
  `spatial-hit-condition-helper`, `bit-set-mask-cse`, `grid-cell-mask-cse`,
  and `packed-grid-primitive-lowering`.
- **Display strategy lowering** — chooses a display representation, prepares
  display inputs, reuses current stack state where possible, and helperizes
  repeated output bodies. Includes `screen-*`, `packed-display-*`,
  `display-byte-*`, `formatted-coord-report-*`, `display-current-x-reuse`,
  `display-stack-reuse`, and `show-sequence-helper`.
- **Setup, preloads, constants, and startup trade-offs** — balances shorter
  main code against setup cost and available registers. Includes
  `constant-synthesis`, `preloaded-constant`, `auto-preload-initial-state`,
  `duplicate-preload-store-reuse`, `duplicate-preload-register-elision`,
  `startup-aware-constant-preloads`, and
  constant-demotion rescue candidates.

When adding a new reported name, prefer documenting it as a leaf under one of
these families unless it introduces a new proof model, machine feature, or
pipeline phase.

## 4) AST and source-level rewrites

For bounded scalar operands, the constant folder can replace
`max(i, j) + min(i, j)` with `i + j` when both expressions read the same two
integers. For two decimal digits it can replace `digit_set(i, 1, j)` with
`j`. These rules require stable reads. They preserve preceding keyboard
stops and exclude calls and indexed expressions. An update that could put
an array element out of range invalidates the corresponding bound.

An unconditionally evaluated singleton draw has a known result and advances
the generator. For example, `halt(9 - (3 == random(3..3)))` emits `3B 08 50`.
The compiler keeps the draw in its branch, including when a short circuit
can skip that branch.

These transformations run on source constructs before machine lowering:

- `constant-indexed-state-resolution` substitutes a direct register access for an array or group element with a known index. The index must be integral and within the declared bounds. A scalar such as `slots_1` has its own register even when the program also uses `slots[1]`.
- `affine-indexed-selector-reuse` — if an affine dynamic index such as `physical - 3` already evaluates to the physical register number for a contiguous bank member, uses that variable as the MK-61 indirect selector instead of allocating and filling a separate selector.
- `indirect-memory-alias-selector` — chooses the cheapest proved indexed-bank selector offset using the MK-61 two-digit indirect-memory register table, so values such as `17..19` or proved negative aliases can directly select bank registers and avoid a scratch selector or a larger arithmetic offset.
- `fractional-indirect-addressing` — if `bank[int(selector)]` targets a physically aligned contiguous bank and `selector` is already in `R7..Re`, uses that register directly as the indirect-memory selector. This relies on MK-61 indirect memory addressing ignoring the fractional tail, so packed coordinates can select by their integer part without an explicit `К [x]`. When the lowering proves that exact `int(selector)` form, it marks the indirect op so later IR passes may also reuse the selector register's post-indirect integer-part side effect.
- `destructive-selector-operand-order` — for deterministic commutative primitives such as `bit_and(table[int(coord)], bit_not(frac(coord)))`, evaluates the fractional operand first and leaves the destructive indirect-memory access last. This preserves the packed coordinate tail while still allowing `fractional-indirect-addressing` to use the coordinate register itself as the selector.
- `indexed-selector-cache` — when repeated dynamic bank accesses share the same index expression, reuses the cached selector directly or derives a sibling field selector by applying only the contiguous offset delta.
- `computed-dispatch` — for source-level exhaustive match chains (typically `k >= 3` cases and no `otherwise`), solves a post-layout affine selector formula and emits a computed indirect jump path (`К БП r`) instead of compare chains.
- `display-string-inline` — moves text templates directly into `pause`, removing separate temporary definitions.
- `display-string-guarded-show` — hoists guarded string value selection into the display path when safe.
- `display-string-assignment-elimination` — deletes compile-time removable display-string assignments that only flow into later `pause` inputs and are never consumed elsewhere.
- `display-edge-whitespace-trim` — removes leading/trailing whitespace around templates that does not affect display output.
- `expression-constant-folder` — precomputes constant expression subtrees.
- `entered-current-x` — consumes the currently keyboard-entered X value for the `entered()` builtin without emitting a second stop, clearing tracked X aliases because the value is already live in X.
- `current-x-unary-derivation` — when a single-argument X-transform intrinsic (`abs`, `sign`, `frac`, `sqr`, etc.) consumes a value already proved live in `X`, emits only the transform opcode instead of recalling the argument first.
- `current-x-indexed-reuse` — after a dynamic indexed recall or store leaves `bank[i]` in `X`, an immediately following read of the exact same indexed expression reuses `X` instead of emitting another `К П→X selector`. The fact is expression-exact and is cleared by X-clobbering operations and control-flow boundaries.
- `show-read-fusion` — merges `pause(...)` with a following `read`-based assignment/input path into one calculator `С/П`: `pause(...); x = read()` or `pause(...); x = int(read())` / `frac(int(read()))` forms share the same input stop and avoid emitting a second `С/П`.
- `running-display-preview` — lowers `preview(expr)` as expression preparation only, leaving the value visible without inserting a calculator `С/П`.
- `show-read-decrement-underflow-fusion` — merges `pause -> input -> decrement -> if (counter < 0) ...` into one compact sequence, keeping input in `Y` across the decrement-underflow check.
- `show-read-stored-decrement-underflow-fusion` — the stored-input variant for nested consumers: it keeps the input's ordinary register store, but still restores the same input from `Y` after the decrement-underflow check so the first following expression can use current-`X` scheduling.
- `show-read-stored-indirect-decrement-underflow` — selected only by full-program rescue: for stored-input variants whose counter lives in R0..R3, uses `К П->X r` to mutate the counter, immediately recalls the counter for the `< 0` test, and restores the stored input through `П->X input`. This preserves ordinary counter storage while removing the explicit `1; -; X->П counter` sequence.
- `show-read-stored-decrement-recall-sync` — speculative size-rescue variant for the stored-input path: restores the already stored input with `П->X` instead of `X↔Y`, keeping the same local cell count while exposing a real X2 sync for downstream recall/dot optimizations.
- `show-read-stack-stop-risk-lowering` — a generalized "stack-stop fusion": when a single plain `pause` source value (`stake`) is combined with a freshly read input across the stop, it keeps `stake` in `Y`, transforms the input in `X`, and computes the result directly on the stack with no input register. It recognizes any pure shape `wrap*( stake (op) g(input) )` where `op` is `+`/`-`/`*`/`/` (non-commutative ops keep `stake` on the left so they map to the machine's `Y op X` order), `g(input)` is a chain of single-argument X-transform intrinsics over the input (e.g. `sin`, `cos`, `tg`, `sqrt`) optionally fused with one single-digit additive/scaling constant, and `wrap*` is an outer chain of X-transform intrinsics (e.g. `int`, `frac`). The input leaf may be a direct `sin(read())` or a stored input field, avoiding a source-visible throwaway field. The classic `int(stake * (1 + sin(read())))` robber-fight idiom is the canonical case and lowers byte-for-byte identically; the generalization never grows a program because every accepted form reuses the same kept-in-`Y` stack sequence.
- `loop-carried-prompt-x` — for loops shaped as `pause(screen); key = read()` where every non-terminal branch assigns the next `screen`, removes the register-backed prompt state and leaves the next visible value in `X` for the loop-back stop. If the prompt starts from a startup stack input (`stack.X`, `stack.Y`, `stack.Z`, or `stack.T`), an allocated sibling field initialized from the same stack slot can seed the first prompt.
- `loop-carried-prompt-input-branch` — after a loop-carried prompt stop, branches directly on the read key with no extra store when the branch condition consumes only that input.
- `loop-carried-prompt-input-dispatch` — after a loop-carried prompt stop, dispatches directly on the read key with no intermediate variable, while preserving the prompt flow across loop back-edge.
- `loop-carried-prompt-decrement-underflow` — after a loop-carried prompt stop, handles scalar or constant-indexed `resource--; if resource < 0 ...` patterns by checking underflow in-line. It keeps the input value in `Y`, emits `F x<0` branch flow, and restores `X/Y` state only where required for the next prompt consumer.
- `modulo-false-branch-exclusion` — when the false path of `frac(x / n) == 0`
  reaches a numeric residual dispatch, records the finite excluded values
  `0`, `n`, and `-n`. Integer-domain dispatch defaults such as
  `sign(n - x)` can then skip the adjacent residual `+/- 1` adjustment when
  the excluded boundary is exactly the missing value.
- `show-read-guarded-transfer` — rewrites `show; x=input; decrementTarget -= x; if decrementTarget < 0 { halt } ; incrementTarget += x; if incrementTarget < 0 { halt }` into one stack-based sequence that keeps the read value on the stack across both guarded updates.
- `comparison-guarded-update-selector` — speculative whole-program candidate
  that forces `abs`/`sign` comparison masks for guarded `+=`/`-=` updates, then
  keeps the candidate only if the final layout is smaller.
- `counted-loop-unroll` — replaces small constant-trip counted `while` loops with explicit per-iteration copies when the induction variable updates are simple linear steps and entry values are known constants; this removes the loop machinery and registers update logic.
- `counted-loop-unroll-free-scratch` — runs counted-loop unrolling together with residual-dispatch scratch freeing (`freeResidualDispatchScratch`) as one candidate.
- `state-init-counted-loop` — recovers the compact one-cell `F Lx` counted-loop lowering for countdown loops whose counter carries its initial value on the state field (`time: counter 0..N = N` + `while time >= 1 { …; time-- }`). When that counter is used solely by the loop in the top-level entry body, the state initializer is rewritten into an explicit `time = N` immediately before the loop, matching the already-supported explicit-init form byte-for-byte while staying re-runnable (the inline store re-arms the counter on every `С/П`, unlike a setup-only preload).
- `setup-only-counted-loop-init` — speculative companion to `state-init-counted-loop`: keeps the countdown initializer in the generated setup program and still emits the compact `F Lx` loop. This mirrors hand-entered MK listings whose loop counter is loaded before the main program starts; considered only in size-rescue compiles and selected only when the whole program shrinks.
- `initialized-counted-while-loop` — compiles `x = N; while x >= 1` / `> 0` loops with `x--` in the last body statement into compact `F Lx` loops when the pattern is safe (intervening statements do not touch `x`, loop body has non-terminating tail, and the loop register has an `F Lx` opcode).
- All three counted-loop init strategies above (`state-init-counted-loop`, `setup-only-counted-loop-init`, `initialized-counted-while-loop`) share one loop recognizer (`recognizeCountedWhileLoop` over `unitDecrementCountedWhileTarget`) and one emit tail (`emitCountedWhileBody`): they accept the same equivalent condition spellings (`x >= 1`, `x > 0`, `1 <= x`, `0 < x`) and differ only in how the counter's starting value is supplied (inline store, setup preload, or state-field initializer normalized to an inline store). `counted-loop-unroll` is a separate family that targets ascending `while v < bound` / `<= bound` loops, not the unit-decrement countdown.
- `domain-error-guard` — replaces a terminal-error guard (`if <expr> <op> 0 { halt("ЕГГОГ") }`, including a call to a proc whose body is just that trap) with a single self-trapping domain opcode that raises ЕГГОГ exactly on its mathematical domain (all proved on hardware in `native/tests/emulator_mk61_test.cpp`): `F √` for `<` (traps iff X < 0), `F lg` for `<=` (iff X <= 0), and `F 1/x` for `==` (iff X == 0, division by zero — the exact equality trap regardless of sign). `>`/`>=` reduce to the swapped difference. The guard computes the comparison difference into X so the trap fires iff the condition holds; otherwise it falls through into the false branch. This collapses the compare + conditional branch + shared trap into one cell, and when every caller of a shared trap proc is converted the proc becomes dead and is dropped. Speculative (`domainErrorGuards`): adopted only when the whole program ends up smaller. Examples: rambo-iii 139→135, alaram 80→76, dungeon 85→83, wumpus 105→103.
  Range-proved inverse trigonometric guards use `F sin^-1` directly for one-cell `abs(X) > 1` traps: `X > 1` / integer `X >= 2` when the source range proves `X >= -1`, and `X < -1` / integer `X <= -2` when it proves `X <= 1`. The successful path overwrites X with an angle-mode-dependent result and is treated as clobbered, matching the existing domain-guard model. `F tg^-1` is not modeled as a finite-input trap because large arguments saturate toward the selected angle maximum instead of raising `ЕГГОГ`.
- `indexed-assign-zero-domain-guard` — extends the adjacent store+trap fusion to dynamic indexed stores. After `cells[i] = expr`, `К X→П i` leaves the stored value in X, so an immediate `if cells[i] <op> 0 { halt("ЕГГОГ") }` can emit the self-trapping opcode directly without a redundant `К П→X i`. It now shares the same comparison→opcode table as the scalar guards (`planDomainErrorGuard`): `<`→`F √`, `<=`→`F lg`, and `==`→`F 1/x` (the equality trap the earlier bespoke indexed table could not express). All store-then-trap fusions (`domain-error-guard`, `assign-zero-domain-guard`, `indexed-assign-zero-domain-guard`, and the unit-decrement guards) emit their trap through one shared `emitDomainTrapOnX` tail.
- `assign-zero-fallback-store` — defers the register store for `x = expr; unless x { x = fallback }` until after the zero fallback. The branch tests the just-computed X value, emits the fallback only on the zero path, and performs one shared `X→П`.
- `prior-random-branch-stack-reuse` — for `old = random_state; random_state = random(); if old - random_state < 0 ...`, keeps the old random in Y while storing the new random, then branches on the subtraction without spilling `old`.
- `prior-random-fractional-decrement` — recognizes guarded fractional decrements of the form `old=random_state; random_state=random(); step=int((old+random_state+1)*factor*amount/divisor)/scale; if frac(amount)-step <= 0 trap else amount -= step`. It keeps `frac(amount)` and the old random on the stack, and reuses a just-stored amount in X when the source flow leaves one there.
- All three optimizations for a previous draw recognize `old = seed` followed by
  `seed = random()` or `seed = random(0, 1, seed)`. The emitted sequence
  recalls the seed, executes `В↑` and `К СЧ`, then stores the draw. This
  leaves the old value in Y and the new value in X. A one-statement helper
  that supplies its seed explicitly can share the sequence across call sites.
  Scaling a draw changes the stack, so this shortcut requires unit scale.
- `show-read-guarded-transfer` uses the same `F √` trap for a negative balance
  as the other store and domain check combinations.
- `decrement-zero-domain-guard` — when a unit decrement is followed by a terminal `x == 0` error guard and no compact `F Lx` counter opcode is available, stores the decremented value and uses `F 1/x` as the zero trap.
- `startup-aware-constant-preloads` — tries a variant that leaves setup-expensive synthesized constants inline, such as decimal powers built with `F 10^x`, when that lowers estimated startup+program cost without increasing the main program size.
- `intent-read-lowering` — inlines direct `read()`-driven arguments when they are used to initialize x-param stake/sin procs and related intent states.
- `intent-domain-lowering` — normalizes special intent types into a base form for later compilation.
- `packed-counter-stripes` — packs dense counters into a shorter representation.
- `sentinel-decimal-pack` — packs dense counters with a leading decimal sentinel to preserve leading-zero fields.
- `x-param-state-elision` — removes redundant transition states when rule/function parameters are consumed directly from `X`.
- `tail-copy-assignment-fusion` — merges copy assignments in tail blocks into one write pass.
- `if-chain-dispatch-canonicalization` — turns long `if` / inverted `if !=` chains that test the same deterministic expression against constants into a single dispatch template.
- `constant-guarded-call-inline` — inlines a guarded call when used once and safe.
- `common-branch-tail-hoisting` — merges identical tails from similar branches.
- `scalar-return-inline` — substitutes a scalar formula before allocating parameter registers. The formula must read its sole argument exactly once, unconditionally, and access no other state. A single call can inline the entire formula. Multiple calls can inline simple transformations costing at most two cells per use after loading X, such as `-x`, `abs(x)` and `x + 1`. Multiple calls can also share an X-argument helper if the compiler proves the formula implements the same signed fractional remainder for every possible rounded quotient.
- `single-use-tail-inline` — inlines a one-time tail instead of emitting a separate call.
- `expression-helper` — builds a shared helper for a pure, expensive expression when repeated use count makes it profitable after cost gating.
- `expression-helper-call` — replaces repeated inline compilation of the same pure expression with a helper call (`ПП`) when that helper already exists.
- `near-any-helper` — emits a shared helper for `near_any`-style checks that computes absolute deltas and compares against a precomputed radius.
- `repeated-x-param-self-assignment` — for consecutive `x = f(x)` / `x = f(x)` (or indexed equivalents) on the same target, emits two x-param calls in one X-based chain and stores once.
- `single-use-guard-substitution` — removes a one-shot assignment if it can be substituted directly into a following condition and the lowered cost is strictly lower.
- `compact-dispatch-simplification` — compresses small dispatches to a minimal jump tree.
- `one-shot-loop-init-hoist` — hoists a proved one-shot prefix out of the turn
  loop. The first loop statement may be `if guard == 0 { guard = nonzero;
  init... }` with an optional `else`; the rest of the loop may contain an
  arbitrary steady-state suffix. The `then` initializer is emitted once before
  the loop, while the rewritten loop contains `else...` followed by the original
  suffix. The guard must start at zero, have exactly one read and one write in
  the whole program, and the loop may not contain exact machine-code statements.
  Dead-state elimination then removes the guard register. On the focused
  `PrefixedOneShotInit` probe this composes with downstream scheduling to reduce
  the listing from 13 to 6 cells and frees one register.
- `if-branch-order-inversion` — reorders condition branches so profitable paths are checked earlier.
- `guarded-prologue-gadget` — creates one guarded prologue for multiple branches where logic is equivalent.
- `dead-state-elimination` — removes state fields that do not affect outcomes.
- `identity-assignment-elimination` — removes useless assignments like `x = x`.
- `terminal-display-fusion` — folds a terminal calculator error display followed by a bare halt into the error instruction. Numeric `pause` and `halt` keep their separate stops, even when both display the same value.

## 5) Control-flow and jump strategy rewriting

The control-flow family is where the largest byte savings are found.

- `branch-removal` — removes `if/else` when the target value can be computed arithmetically.
- `comparison-boundary-normalization` — shifts integer thresholds when writes preserve integrality. Swapping the operands also requires the same zero and sign tests after decimal alignment. In a sensitive comparison such as `10 > x`, the compiler subtracts in source order before changing the sign of the rounded difference.
- `residual-guarded-update` — compacts guarded self-updates such as `if x >= N { x -= N }` by reusing the comparison residual already left in X. The same residual is now exposed to the first statement of the opposite branch when that statement consumes the exact `x - N` value.
- `branch-residual-x-reuse` — after an ordinary comparison branch, reuses the residual left in X for the first branch statement when it is the same expression (`pause(expr)`, `halt(expr)`, or `target = expr`). Special condition lowerings with different X contracts, such as small-set helpers and remainder-zero tests, are excluded.
- `arithmetic-if-select` — performs conditional selection through arithmetic instead of jumps.
- `arithmetic-if-update` — performs conditional assignment in one path instead of multiple instructions; the speculative comparison-mask variant can try `if x == c { y += d }` as `y += d * (1 - sign(abs(x - c)))` and keep it only when the whole layout shrinks.
- `arithmetic-if-extrema` — computes `max/min` using shorter conditional forms.
- `zero-condition-test` — emits zero tests in the shortest variant instead of expanded `if`.
- `negated-zero-test` — emits zero-bound comparisons such as `x <= 0`, `x > 0`, `0 >= x`, and `0 < x` as `x; /-/; F x?0`, avoiding the longer materialized `0; x; -` comparison when the sign-inverted direct test is equivalent.
- `dispatch-lowering` — converts dispatch nodes to short jump sequences.
- `dispatch-default-merge` — shares one tail when different `default` branches are identical.
- `dispatch-case-ordering` — reorders numeric cases for the shortest residual
  compare chain. A size-rescue candidate can also keep source order
  (`source-order-dispatch-layout`) so the full layout/search pipeline can choose
  it when local residual ordering blocks a cheaper global layout.
- `dispatch-source-register` — keeps selected source in a dedicated register in advance.
- `numeric-dispatch-residual-chain` — packs numeric check chains in tail lowering form.
- `dispatch-default-residual-sign` — derives `sign(selector - bound)` /
  `sign(bound - selector)` from the residual `selector - lastCase` already left
  in X at a numeric dispatch `default`, optionally multiplying by a numeric
  scale, so the selector does not have to be recalled just to compute the sign.
  If the selector is a declared integer `counter` and an enclosing branch has
  proven the adjacent boundary value impossible (for example the false branch of
  `abs(key) == 5`), `dispatch-default-residual-sign-domain` can also skip the
  one-cell residual shift between `bound` and `lastCase`.
- `terminal-if-direct-branch` — turns final checks into direct branches.
- `terminal-branch-end-elision` — removes the final redundant jump at block end.
- `nested-guard-shared-failure` — uses one shared failure handler for nested guarded branches.
- `dead-proc-elimination` — removes unreachable lowered procedures after `match/effect` pass by collecting reachability from entries and call sites.
- `ephemeral-input-branch` — shortens one-off input paths into compact branches.
- `ephemeral-input-dispatch` — chooses input-based dispatch through denser tables.
- `decrement-underflow-branch` — decrements and immediately handles underflow in one step.
- `decrement-underflow-domain-guard` — fuses unit decrement and terminal `halt("ЕГГОГ")` underflow paths through `F sqrt` when the branch target is exactly a one-cell domain-error stop.
- `indirect-underflow-decrement` — for `x--; if x < 0 { terminal... }` on counters allocated to R0..R3, uses the indirect pre-decrement side effect as the actual store, then recalls `x` for the branch test. The transform is gated as a rescue candidate because the indirect recall changes the stack shape and must compose with surrounding input/branch scheduling.
- `fl-decrement-zero-branch` — a dedicated “decrement and test zero” sequence in one short block. Besides fields whose declared minimum is positive, it accepts `counter 0..N` when a positive literal initializer, a unique unit decrement, a terminal non-positive edge, and the absence of other writes or opaque raw effects prove by induction that the value is positive whenever the pair is reached. The fused destructive update is selected before generic temporary-X forwarding, including in nested blocks, so the `F L0`..`F L3` side effect remains the authoritative persistent state update.
- `fl-dead-flag-branch` — lowers `flag == 1` / `flag != 0` and their inverted
  forms through `F L0`..`F L3` when the state domain is exactly `{0,1}`, the
  flag is allocated to `R0`..`R3`, and structured control-flow proves that the
  destructive FL register effect cannot be observed. Every continuing path
  must overwrite the old flag before reading it; terminal paths need no
  overwrite. Calls and nested branches are followed conservatively, while
  unresolved, recursive, raw, or escaping control flow rejects the rewrite.
- `one-based-modulo-normalization` — for a proved non-negative scalar, folds
  `x = frac(int(x) / N) * N; if x <= 0 { x += N }` into
  `frac((int(x) + N - 1) / N) * N + 1`. The non-negative range proof is required:
  MK-61 `К {x}` keeps a negative fractional sign, so the formula is not sound for
  signed/unknown packed temporaries.
- `if-branch-order-inversion` — reorders branches so downstream lowering is shorter.
- `x-preserving-false-branch` — preserves current X value in the false branch.
- `x-preserving-fallthrough-branch` — preserves current X value in the true
  fallthrough branch after a direct zero-test when the first branch statement
  immediately consumes the same scalar (for example `halt(x)`/`pause(x)`).
- `equality-zero-fallthrough` — marks the true branch of a simple `a == b`
  comparison as having zero already in X, so `halt(0)`, `pause(0)`, and similar
  immediate zero consumers do not materialize a fresh zero. A direct
  equality-to-zero test can also feed a following packed score
  zero-accumulator entry when the next statement is the matching helper call.
- `inequality-zero-false-branch` — marks the false branch of a proved `expr != 0`
  test as having zero already in X, covering the same immediate zero consumers on
  the branch target.
- `current-x-negated-zero-test` — for `x <= 0` / `x > 0` shapes where `x` is
  already in X, emits a single sign flip and the normal direct zero-test instead
  of materializing `0 - x` through `0; П→X x; -`.
- `small-set-condition-lowering` — lowers small `set` conditions to compact code.
- `cell-membership-clear-reuse` — reuses a computed membership mask when clearing the same assignable bit collection, including indexed bank cells with prepared indirect selectors, and eliminates duplicate mask construction.
- `cell-membership-set-reuse` — reuses a computed membership mask when setting one cell in an `if` suffix.
- `cell-membership-mask-run-reuse` — extends membership mask reuse across a short run of set updates.
- `membership-mask-current-x-scratch` — when a membership mask expression is
  already in current X, stores the reusable scratch copy directly from X instead
  of recalling the mask register first.
- `membership-mask-stack-test-reuse` — after saving such a reusable mask
  scratch, keeps the same mask in the stack for a simple collection load and
  emits the membership `К ∧` without recalling the scratch for the test itself.
- `mask-stack-op-reuse` — applies the same stack-resident scratch-mask idea to
  adjacent `bit_set`/single-bit/grid-mask helper paths, skipping the first
  scratch recall when the collection side is a simple stack load.
- `bit-mask-condition-helper` — lowers `bit_has(mask, index)` comparisons through a shared bit-mask helper (`ПП` + test opcode).
- `spatial-hit-condition-helper` — routes `bit_has(...)` conditions through the shared spatial-hit helper path.
- `near-any-helper-lowering` — replaces near-threshold comparisons with a shared near-any helper when helper statistics show lower total cost.
- `remainder-zero-test-lowering` — lowers `%` comparisons to zero into quotient/fraction checks with one direct zero test.
- `residual-elseif-compare` — fuses deterministic `if/else if` compare chains into one base compare plus residual adjustment.
- `condition-current-x-reuse` — if one compare operand is already in X and the other is a simple stack load, emits compare directly without reloading.
- `max-assign-equality-branch` fuses `target = max0(candidate, target)` followed by `if candidate == target` by using the candidate that `К max` leaves in Y after storing the new target value. The candidate must be pure and independent of `target`. The same fusion applies to `max` when the operand ranges prove that the zero rule cannot affect the result.
- `negative-zero-threshold-flow` — emits preloaded threshold-flow test through negative-zero selector machinery for tighter `>= / <` checks.
- `assign-zero-domain-guard` — when a scalar assignment is directly followed by a terminal error check over the same value (for example `x <op> 0`, or a range-proved `x > 1` arc trap), fuses the assignment and trap branch into one domain-guard opcode using the same register value in X.
- `error-stop` — uses the dedicated one-cell `ЕГГ0Г` error-stop path for literal terminal halts when supported, bypassing generic literal-stop lowering. This is terminal-only: resumable `pause("ЕГГ0Г")` uses the same trap plus an explicit skipped padding cell.
- `terminal-literal-stop` — lowers supported literal terminal halts through the dedicated literal terminal path and records this compact terminal stop strategy.

Machine-level variants around branches:

- `tail-call-lowering` — rewrites final calls into a tail-safe short form.
- `tail-branch-inversion` — flips the branch condition when shorter.
- `tail-call-layout` — reorders tail calls to fit better in layout.
- `function-tail-call` — does the same for function tail calls by converting call to direct jump.
- `function-tail-recursion` — when a function tail-calls itself, emits a loop.
- `terminal-rule-tail-call` — turns final rule calls into direct jumps.
- `terminal-loop-screen-elision` — removes terminal `pause` duplicates already provided by the following loop header and may inline one-screen loop-header helpers before input.
- `return-suffix-gadget` — shares a common suffix after `return` across similar regions. It runs before continuation composition and tail-call lowering so an explicit `call; return` boundary remains available for proof. For matching direct-register `a+b` / `a-b` producers it may canonicalize subtraction as `(-b)+a`, expose one shared sequential suffix, and retain the rewrite only when the complete gadget has a strict net cell saving; unmatched subtraction is left unchanged.
- `shared-call-tail` — keeps one shared tail after calls instead of duplicates.
- `shared-straight-line-helper` — turns repeated straight-line opcode runs into
  one helper body with `В/О`, covering the general non-terminal form of "enter a
  shared body, then continue at the original call site." The
  `shared-call-body-helper` whole-program candidate also lets such bodies contain
  direct `ПП` calls, and is adopted only when the final program shrinks.
  `multi-entry-straight-line-helper` reuses suffixes of an already-selected
  helper by adding internal entry labels instead of allocating another helper.
  It can also promote a unique longer body into an anchored helper when enough
  external repeated suffixes enter that body to pay for the extra call/return
  overhead. This models MK-61 programs that deliberately call into the middle of
  an arithmetic tail without requiring source-specific procedure names.
  `callee-hole-straight-line-helper` generalizes this to repeated regions that
  differ only in one or more direct leaf-call targets. Callers charge a globally
  unused selector and enter one skeleton whose leaf call is `К ПП r`. Stable
  `R7..Re` selectors carry the leaf address directly. When none is free, the
  pass may use `R0..R6` with an address value adjusted for the hardware's
  pre-decrement/pre-increment, but only if an equality-domain proof shows that
  the resulting `X`/`X2` difference is erased from `X/Y/Z/T/X2` before any
  store, branch, call, or other observation. The final static gate independently
  replays that proof over resolved opcodes, re-evaluates every adjusted selector
  value, and matches every annotated leaf to its delivered program address.
  Candidate boundaries are X2-context aware: a body may contain digit-entry,
  `.`, `/-/`, or `ВП` only when each restore is preceded by its required
  context inside the shared body, and extraction refuses starts/ends that would
  insert a helper call or `В/О` return next to an X2 restore. After leaf calls
  have been materialized as one proved indirect hole, the completed skeleton
  remains subject to the normal final-layout profitability checks; local body
  savings alone are not accepted when their labels enlarge the delivered
  program.
- `jump-thread` — rewires jump chains into a straight flow.
- `jump-to-next-threading` — removes jumps that only go to the next label.
- `redundant-prologue-elimination` — merges repeated prologues while preserving side effects.
- `repeated-unary-update-arg-temp` — routes the argument of repeated single-argument X-transform intrinsic calls (the `pow10`/`sqr`/`int`/`frac`/`sin`/… family, not just `pow10`) through one hidden scratch when that exposes shorter shared straight-line tails than spelling each argument inline. Statements are grouped by their structure modulo the routed argument and constant array indices, so a repeated shape is canonicalized even when its occurrences are not adjacent.

## 5a) Candidate variants and layout re-trials

The `report.candidates` array in `report` shows lowerings that were recompiled and scored during best-fit selection, then one entry is marked `selected`. These are distinct from always-on `report.optimizations` entries.

Many candidate IDs are generated from a small set of orthogonal axes rather
than being independent rewrites. Read names such as
`domain-error-guards-unroll-setup-counted-loop-<layout>` as "enable the
domain-error rewrite, enable counted-loop unroll, allow setup-counted-loop
initialization, then try a specific procedure layout." The common axes are:

- **Feature toggles**: `domain-error-guards`, `show-read-guarded-transfer`,
  `counted-loop-unroll`, `setup-counted-loop`, `stack-resident-temps`,
  `x-param-value-function`, `packed-counter-stripes`, `sentinel-decimal-pack`, and
  `inline-floor-packed-row-expression`.
- **Canonicalization/support toggles**: `free-residual-dispatch-scratch`,
  `if-chain-dispatch-canonicalization`, `repeated-unary-update-arg-temp`,
  `coalesce-copies`, and constant preload demotion/reclamation.
- **Layout axes**: late terminal-if variants, branch-order trials, procedure
  order (`call-count`, `size-asc`, `size-desc`, `reverse`), helper/procedure
  hoisting, and tail-branch inversion.
- **Helper-sharing axes**: random-cell, bit-mask, straight-line body, sibling
  proc, and call-body helper extraction.

The long candidate names are kept because they make the selected compile path
unambiguous in reports; the generalized model is the axis combination above.

This axis model is realized by a declarative candidate composition engine in
`native/src/core/compiler.cpp`:

- Each speculative variant is a `CandidateSpec` — a `LoweringOptions` flag bundle
  plus a stable name/detail and a gate (`always`, `sizeRescue`, or `unaryArg`).
- `enumerateStaticCandidateSpecs` yields the source-determined specs (including
  the proc-layout combinations generated from `PROC_LAYOUT_MODIFIERS`) in a fixed
  order; the gates reproduce the former `trySizeRescueCandidate` /
  `tryUnaryArgCandidate` conditions, so the candidate set, order, and names are
  unchanged from the earlier hand-written sequence.
- Two probe-driven providers (`reclaimCoalescedPreloadCandidates`,
  `demoteConstantIndirectFlowCandidates`) build extra specs from trial compiles
  at fixed positions.
- `enumerateExpansionCandidateSpecs` fills the remaining matrix holes by crossing
  the size-reducing bundles that were never combined with a placement strategy
  (currently `stack-resident-temps`, `shared-bit-mask-helper`, and the dual-use
  constant indirect-flow selector bundle, with/without tail-branch inversion)
  with the proc-layout modifiers. It runs only in the rescue regime — when the
  standard search still leaves the program over the selected profile's official
  cell window — so
  in-budget programs never pay for the broader search and stay byte-identical.
- In strict mode, candidate probes that fail solely because the intermediate
  layout is over the official window may be recompiled internally as analysis
  probes. This keeps over-window intermediates rankable, so a later rescue
  combination can still be selected if its final result fits; strict public
  output is still rejected unless the selected result satisfies the requested
  budget.

Because selection (`selectBest`) is minimum cell count, broadening the candidate
set can only keep a program the same size or shrink it, never grow it. A
no-regression guard in the native test suite
(`native/tests/example_sizes_test.cpp`) enforces `steps <= baseline` against the
committed example oracles under `native/oracles/`.

- `late-layout-if-variant` — re-runs lowering with an aggressive terminal-if lowering variant after full layout.
- `late-layout-branch-order` — re-runs with swapped terminal-if branch order after full layout.
- `late-layout-if-branch-order` — combines aggressive terminal-if and branch-order re-runs after full layout.
- `fast-candidate-search` — when the prioritized size-rescue batch produces an implementation within the rescue limit, `fast-rescue-candidate-pruning` skips unrelated ordinary candidate families but retains final proof/layout and preload-demotion refinement. This is intentionally not an immediate return: a boundary result can still shrink when a setup constant is inlined to release an indirect-flow register. Expensive final-frontier composition must satisfy the configured fast-search cost threshold unless the ordinary search has constructed a multi-constant register-releasing chain whose benefit depends on final layout. Merely reaching exactly 105 cells does not bypass the threshold. A `fast-candidate-search` optimization marker records completion.
- `break-even-indirect-call` — hoists procs/shared helpers and evaluates a guarded indirect-call candidate to collapse repeated direct calls into one-cell indirect flow.
- `hoisted-helper-indirect-layout` — hoists shared helpers before re-layout and recompiles for better preloaded indirect flow.
- `hoisted-proc-indirect-layout` — additionally hoists ordinary procedures before re-layout for tighter call/jump sequences.
- `if-chain-dispatch-canonicalization` — rechecks constant if/else-if dispatch shape under a full-layout candidate pass.
- `free-residual-dispatch-scratch` — frees residual dispatch scratch in a candidate pass.
- `dual-use-constant-indirect-flow` — lets existing setup constant preloads double as immutable indirect-flow selectors in a candidate pass. For positive subunit constants the selector can also use the normalized mantissa shape directly: e.g. `0.22600029` may be preloaded as `2.2600029E-1`, whose stable indirect target is `29`, so numeric recalls do not need a `К{x}` recovery cell. That natural form is only credited when the target remains stable without retargeting; if deleting an address byte would move the target, the optimizer keeps the prefix form because retargeting the mantissa would change the numeric constant. When the requested target is not the mantissa-tail target, the older integer-prefix form is still used and numeric recalls recover the fractional part explicitly. The full selector/layout cross-product remains reserved for slow candidate search.
- `retunable-natural-fractional-selector` — lets a compiler-generated numeric lowering certify that the final two mantissa digits are unobservable to every data use. The preload keeps the mathematical base value during lowering; natural-target component layout fills those digits from the final helper address and then repeats the numeric indirect decoder, ordinary-recall provenance, CFG, return-stack, data-stack, X2, selector-stability, and final-size proofs. The certificate is attached to the generated AST number and all emitted uses, so an ordinary user literal with the same numeric value cannot inherit it through helper deduplication or constant preloading.
Natural-target layout branches share immutable command payloads, including
proof metadata, while copying only their segment geometry. Rewriting an opcode
creates a new payload, and final output materializes independent `MachineItem`
values. This is a search-representation optimization: it does not change the
candidate set, its deterministic ordering, size costs, or any proof gate.

- `natural-target-companion-selector-rebind` — when component placement for one
  natural target relocates an unrelated existing indirect-flow target, rebinds
  that companion selector in the same transaction. The selector must already
  be certified as address-only from a literal runtime preload, have one
  authoritative target, use a stable unwritten register, and have no ordinary
  data or indirect-memory use. Decimal, canonical raw-BCD, and certified
  fractional address encodings are decoded again after relocation; generated
  setup expressions, visible data projections, ambiguous targets, and mutable
  selectors fail closed. The final artifact repeats command-identity, CFG,
  return-stack, X/Y/Z/T, X2, indirect-memory, and runtime-selector proofs, so the
  rule composes with any lowering ABI without recognizing a function or source.
- `late-bound-runtime-selector-natural-target` — admits a compiler-marked
  two-digit runtime selector as a flexible natural-target register. Every old
  indirect consumer is first expanded back to its typed direct form; only a
  larger set of unrelated direct calls, jumps, or compatible conditionals may
  reuse the register profitably. Marker pairs are associated with the physical
  register, rebound to an opaque label after final component placement, and
  resolved by the common late-decimal binder. The final value-flow proof must
  recover one exact decimal value before every new indirect command, decode it
  to the same command identity, and preserve the selector write-back, CFG,
  return stack, X/Y/Z/T, and X2. Unmarked stores, non-flow reads, indirect-memory
  aliases, ambiguous targets, or observable conditional X2 differences reject
  the entire candidate. The ordinary stable-preload search runs first; one
  runtime selector is then tried in a bounded second transaction against that
  proved geometry, with every existing indirect target retained as a
  preservation anchor. This avoids multiplying the main selector cross-product.
- `dual-use-constant-tail-branch-layout` — combines dual-use constant indirect-flow selectors with tail-branch inversion before layout scoring.
- `alias-x-reuse` — tests value reuse of X at scalar sites for cleaner candidate control-flow.
- `coalesce-copies` — enables copy coalescing candidate before final layout scoring.
- `parametric-sibling-proc` — structurally anti-unifies sibling value functions whose single `return` expressions have identical AST shape and differ at one numeric leaf. It synthesizes one additional parameter, rewrites every typed call, removes the old sibling bodies, and reruns ordinary lowering/layout. Matching is independent of function names and formulas; multi-statement bodies, differing parameter lists, nonnumeric holes, and multiple structural differences fail closed, while final candidate selection still requires a real emitted-size win.
- `free-residual-dispatch-scratch-with-if-chain` — combines scratch-freeing and if-chain canonicalization as one candidate.
- `share-random-cell-helper` — candidates around shared random-cell helper extraction.
- `share-random-cell-helper-hoisted` — same random-cell-sharing candidate with front-hoisted helpers enabled.
- `late-layout-tail-branch-inversion` — tests tail-branch inversion as a late-layout candidate.
- `hoisted-helper-if-chain-tail-branch-layout` — tests helper hoisting + if-chain canonicalization + tail-branch inversion as one candidate.
- `guarded-prologue-gadget-layout` — candidate for guarded prologue gadget extraction after full layout.
- `guarded-prologue-hoisted-proc-layout` — same with hoisted helper/procedure pre-layout.
- `shared-bit-mask-helper-layout` — candidate that enables shared bit-mask helper calls after full layout.
- `shared-bit-mask-helper-hoisted-layout` — same with hoisted helpers enabled.
- `signed-abs-match-pair` — candidate for signed abs/sign normalization on match-pair patterns.
- `signed-abs-shared-bit-helper-hoisted-layout` — combines signed abs/sign candidate with hoisted bit-mask helper calls.
- `signed-abs-shared-bit-helper-hoisted-proc-layout` — combines signed abs/sign candidate with hoisted helper/procedure layout.
- `comparison-guarded-update-selector` — candidate that tries abs/sign comparison masks for guarded arithmetic updates after full layout, so locally longer branchless forms are adopted only when they pay back globally.
- `packed-counter-stripes` — candidate that packs compatible fixed-width counters into one striped register.
- `sentinel-decimal-pack` — candidate that stores fixed-width non-negative counters as a leading-sentinel decimal value such as `1XXYYZZ`, so leading-zero fields remain distinguishable. For the common three two-digit field shape, the middle field can be read with a dual-use preloaded logical value: `1XXYYZZ` uses `100FF`, which acts as the mask and as the numeric scale for `YY`. The same value has a narrow indirect-flow side effect on MK-61-class machines: stored in a non auto-inc/dec indirect register such as `E`, it reaches address `06`, but first executes the long-side command at address `53`; use it as flow only when that side command is harmless or intentional. The optimizer keeps `100FF` as one hidden mask/scale preload instead of spending separate `800FF077` and `10000` registers.
- `trig-fractional-pack` — candidate gated by `expected_mode_only("grd")` or `expected_mode_only("deg")` that packs one non-negative major counter and one small minor counter as `A + sin(B)`, with reads rewritten through integer/fractional extraction and minor self-updates re-encoded with `sin`. Automatic discovery is limited to small, unambiguous pair sets; use the parameterized candidate when probing a specific pair.
- `repeated-unary-update-arg-temp` — candidate that routes repeated X-transform unary-call arguments through one hidden scratch so repeated helper tails can be shared; only attempted when a cheap structural scan finds a routable-unary shape that repeats within some statement list.
- `x-param-value-function` — candidate that passes simple positive-modulo value-function arguments through `X` instead of allocating a parameter register.
- `x-param-value-function-with-unary-arg-temp` — combines X-parameter value functions with repeated unary-call scratch canonicalization.
- `x-param-value-function-unary-arg-temp-coalesce` — additionally enables copy coalescing for the same value-function / unary-call scratch shape.
- `x-param-unary-arg-shared-call-hoisted-proc` — combines X-parameter value functions, repeated unary-call scratch canonicalization, shared call-body helper extraction, and front-hoisted helper/procedure layout. This lets repeated straight-line bodies that contain direct calls become one hoisted helper after their arguments have been made structurally identical.
- `packed-counter-stripes:<id+id+…>` — parameterized variant for each packed stripe set combination.
- `sentinel-decimal-pack:<id+id+…>` — parameterized variant for each leading-sentinel decimal stripe set combination.
- `trig-fractional-pack:<major+minor>` — parameterized variant for each compatible `A + sin(B)` counter pair.
- `counted-loop-unroll` — candidate that fully unrolls small constant-trip counted loops.
- `startup-aware-constant-preloads` — candidate balancing main/ setup constant trade-offs.
- `counted-loop-unroll-free-scratch` — combines counted-loop unrolling with residual-dispatch scratch freeing.
- `stack-resident-temps` — recompiles with stack-temporary fusion enabled (`<=4` temps lifted with `В↑`) to avoid `X->П`/`П->X` spills.
- `stack-resident-function-entries` — combines stack-temporary analysis with
  stack-argument entries for eligible value functions, so simple function
  parameters can arrive in X/Y/Z/T instead of being stored in parameter
  registers at every call site.
- `stack-resident-temps-hoisted` — same stack-temp fusion candidate with shared helper hoisting enabled.
- `stack-resident-temps-hoisted-proc` — same stack-temp fusion candidate with helper and procedure hoisting enabled.
- `stack-resident-temps-setup-counted-loop` — combined stack-temp fusion with setup-only counted-loop initializers.
- `domain-error-guards` — candidate that rewrites terminal `halt("ЕГГОГ")` style checks to self-trapping domain opcodes.
- `domain-error-guards-unroll` — combines domain-error candidate with counted-loop unrolling.
- `domain-error-guards-setup-counted-loop` — combines domain-error rewriting with setup-only counted-loop initializers.
- `domain-error-guards-unroll-setup-counted-loop` — combines domain-error rewriting with counted-loop unrolling and setup-only counted-loop initializers.
- `domain-error-guards-setup-counted-loop-stack-temps` — combines domain-error rewriting with setup-only counted-loop initializers and stack-temporary residency.
- `show-read-guarded-transfer` — candidate that tries stack-resident read/decrement/increment guarded update fusion.
- `show-read-guarded-transfer-unroll` — combines stack read/decrement/increment guarding with counted-loop unrolling.
- `show-read-guarded-transfer-setup-counted-loop` — combines read/decrement/increment guarded transfer with setup-only counted-loop initializers.
- `guarded-transfer-stack-temps` combines that candidate with stack storage
  for temporary values. When this frees a register, the optimizer can use
  it for a subroutine address and shorten repeated calls.
- `show-read-guarded-transfer-unroll-setup-counted-loop` — combines guarded read/decrement/increment transfer with counted-loop unrolling and setup-only counted-loop initializers.
- `call-count-proc-layout` — procedure reordering by descending call count.
- `size-asc-proc-layout` — procedure reordering from smallest to largest.
- `size-desc-proc-layout` — procedure reordering from largest to smallest.
- `reverse-proc-layout` — procedure reordering in reverse source order.
- `dual-use-constant-indirect-flow-<layout>` — generated for each proc-layout candidate (`call-count`, `size-*`, `reverse`) combining dual-use constant indirect-flow selectors with that procedure order.
- `dual-use-constant-tail-branch-<layout>` — same as above, with tail-branch inversion included in the candidate.
- `call-count-proc-layout-hoisted` — same as above plus front-hoisted procs/shared helpers.
- `size-asc-proc-layout-hoisted` — size-ascending procedure order with front-hoisted procs/shared helpers.
- `size-desc-proc-layout-hoisted` — size-descending procedure order with front-hoisted procs/shared helpers.
- `reverse-proc-layout-hoisted` — reverse procedure order with front-hoisted procs/shared helpers.
- `domain-error-guards-unroll-<layout>` — generated for each proc-layout candidate (`call-count`, `size-*`, `reverse`) combining domain-error rewrite and counted-loop unroll under full layout.
- `domain-error-guards-unroll-setup-counted-loop-<layout>` — generated for each proc-layout candidate (`call-count`, `size-*`, `reverse`) combining domain-error rewrite, counted-loop unroll, and setup-only counted-loop initializers.
- `show-read-guarded-transfer-<layout>` — generated for each proc-layout candidate (`call-count`, `size-*`, `reverse`) combining guarded read/decrement/increment fusion with that proc ordering.
- `inline-floor-packed-row-expression` — computes floor-packed display rows inline to reduce hidden display pressure. The branch-Y/stack-SSA function-entry candidate composes this lowering with its register/stack ABI instead of testing it only as an isolated option.
- `inline-floor-hoisted-proc-tail-layout` — combines inline floor-row lowering with helper/proc hoisting and tail-branch inversion.
- `dead-source-residual-temp-reuse` — reuses a dead source field as the storage
  for a derived residual temp when the later suffix can be proved to read only
  that residual value.
- `dead-source-residual-tail-branch` — combines dead-source residual temp reuse
  with tail-branch inversion.
- `compact-bit-mask-helper-body` — uses the compact historical shared
  `bit_mask` helper body that relies on number-entry stack lift instead of an
  explicit argument lift.
- `compact-bit-mask-helper-tail-branch` — combines the compact bit-mask helper
  body with tail-branch inversion.
- `aggressive-post-layout-indirect-flow` — runs the proven post-layout
  indirect-flow/dark-entry pass even when the primary program already fits,
  keeping the result only if whole-program selection shrinks it.
- `aggressive-post-layout-branch-order`, `aggressive-post-layout-tail-branch`,
  `aggressive-post-layout-shared-call-body`, and
  `aggressive-post-layout-dual-use-constant` — bounded combinations of the
  aggressive post-layout pass with existing layout/value candidates.
- `zero-underflow-constant-rematerialization` is a separately ranked, bounded-growth
  hardware representation choice. After a proved canonical zero, an immutable
  `-99999999` recall followed by a store to R3 can use `X->P3; K P->X3`.
  The selector underflow writes and recalls R3 itself. All execution entries
  must pass the zero proof; raw/manual boundaries, alternate entry into the
  pair, mutable preloads and other destination registers are rejected.
  Clear-X produces canonical zero; the zero edge of a direct equality test
  refines a normalized subtraction result. A finite must-dataflow carries
  these representation facts through X-preserving stores, calls, returns,
  jumps and joins on the authoritative execution-context graph. Unknown
  callers, input/resume entries and X-changing commands poison the fact.
  A fractional seed or a zero test on an unknown representation is insufficient.
  A different destination may borrow R3 only when every continuation proves
  its old value unobserved before overwrite; immutable pool slots are excluded.
  This adds at most one store per site and requires wholly symbolic flow
  ownership. The ordinary layout remains an independent incumbent: local
  growth is admitted only when the complete final artifact wins.
  ROM tests pin visible stack, X1, exponent/dot restoration of X2 and subsequent
  digit entry. The ordinary candidate remains available; freeing a data use
  never by itself authorizes changing the constant's indirect-flow meaning.
  The existing final-layout/preload proofs must rebind every surviving use,
  and final cell count remains the primary selection criterion.
  The default optimizer also compares two complete search roots when this
  hardware representation is available, so allocation, helper selection and
  layout may adapt together instead of extending only the current winner.
  The alternative root is a separate cache identity and cannot expand itself;
  explicit lowering variants do not start another search. Final proof and
  size-first/runtime-tie ranking retain the ordinary incumbent on any failure
  or non-improvement. The comparison and rejection reason are reported as
  `zero-underflow-optimizer-roots`.
  Candidate proof gates run inside each complete search with the candidate's
  actual lowering options. Comparing complete roots does not reapply a
  variant-specific gate with the root's unset flags; this follows the same
  proof boundary as the ordinary/expanded memory-profile root comparison.
  Eligibility uses typed raw/manual/display barriers, not variable names or
  words such as "display" in comments. A scratch variant retains the original
  destination store and its metadata; explicitly anchored stores stay rejected.
- `logical-dse-register-allocation` composes ordinary/exact-stack DSE with
  compact logical coloring as a separate final-size candidate. DSE runs in the
  logical namespace, never on provisional physical aliases. The deletion-only
  result retains surviving opcodes and manual-resume anchors; forced source
  regeneration repeats this cleanup before checking the actual interference
  graph. A dead store therefore cannot create an artificial conflict, and a
  removed conflict cannot leave a clobbering command in the delivered program.
  The current logical phase erases direct stores only. Numeric-entry closing
  stores, VP restoration contexts, external PP commands, raw operations and
  unresolved memory/control effects retain the existing conservative guards.
  The original compact candidate remains independently available. Selection
  also retries logical DSE when ordinary allocation and its initial logical
  coloring fail: an unused input store must not require a sixteenth physical
  register. The cleanup flag travels with the cached candidate and its forced
  regeneration, so an erased conflict never leaves a physical clobber behind.
  Final selection
  still uses full proof-valid final size, then runtime cost, under the same
  105/112-cell target profile.
- `logical-register-lifetime-allocation` counts proved interference rather than
  setup owners. More entry values than physical registers are legal when equal
  numeric setup literals can share colors; a later write while another value
  remains live still separates them. This formerly rejected case uses only a
  bounded greedy witness, never an added exponential search, and retains the
  source-regeneration proof and the target profile's physical register limit.
- `instruction-class-register-allocation` and
  `instruction-class-logical-dse-register-allocation` add an independent
  compact coloring candidate with opcode-derived register domains. Lowered
  `F L0..L3` values stay in R0..R3; indirect operands retain their predecrement,
  preincrement, or stable selector class. Intersecting incompatible roles,
  inconsistent IR metadata, and opcode-F selector aliases reject this candidate,
  not the original program. No source name or game is recognized. A bounded
  greedy list-coloring witness selects the fewest currently admissible colors
  first, with deterministic DSATUR/name ties; it never starts exponential
  speculative search. Raw/fixed hardware colors and the final regenerated
  interference proof remain authoritative. Ordinary data may use Rf only in
  the expanded profile, while the indirect opcode-F class is not inferred.
  Previous compact/DSE candidates remain available; all variants undergo full
  finalization and proof gates, then compete by final cells before runtime.
- `compact-logical-register-allocation` uses the existing logical interference
  graph with its fixed hardware colors and setup ownership, but omits soft
  physical preferences in one deterministic greedy coloring. Unlike pairwise
  merging, this can fill low-register holes and release stable indirect-flow
  selectors. The compiler regenerates setup and code, repeats the interference
  proof and final-layout gates, then compares complete artifacts by size first
  and runtime cost on a tie. The incumbent is retained on failure or growth;
  a failed greedy witness never starts an exponential search. The probe runs
  after incumbent refinement, including programs already within the hardware
  limit. Stock MK-61 retains 105 cells and R0..Re; only the explicit expanded
  mk61s profile has 112 cells and Rf. No source names or game shapes are matched.
- `reclaim-coalesced-preloads` — compiles with forced coalesce-induced register
  sharing to free constants for preload allocation. Its probe bases include
  source-relevant compact bit-mask and dead-source residual variants, so the
  reclaimed-preload result does not depend on whether those variants happened
  to be selected earlier as standalone candidates.
  A post-cleanup free register is only a proposal: source re-lowering can
  resurrect its assignments. Both physical shares and logical allocations
  therefore pass the same regenerated logical interference proof before IR
  cleanup. In particular, an inner loop whose counter was kept in X cannot
  reuse a still-live outer counter merely because its old stores disappeared.
- `logical-register-lifetime-allocation` — when ordinary source allocation runs
  out of registers, lowers once with symbolic register identities, builds the
  complete CFG interference graph, exactly colors it against the target's
  precolored hardware registers, and lowers again with that assignment. At the
  final size-rescue boundary it also probes the already selected lowering even
  when ordinary allocation succeeded. Distinct logical values initialized by
  the same plain setup literal may share their entry color; any later write
  while the other value is live adds the normal interference edge and forces
  them apart. Dynamic/manual/different setup values remain mutually exclusive.
  The regenerated program is independently re-verified before it can become a
  candidate. Generated `F L0..L3` loops attach their logical counter identity
  to the opcode cell rather than its address operand, so fixed loop registers
  do not appear as conflicting duplicate physical anchors in that graph.
- Preload-pool exclusions and reserved suppressed slots constrain every search
  candidate; they do not by themselves select the fixed-lowering path.
  `disable_candidate_search` or explicit lowering flags still do so. This keeps
  ordinary automatic optimization available under the same resource policy.
- `demote-constant-indirect-flow` — recompiles with selective setup-enterable
  numeric constant inlining to free registers for post-layout indirect-flow
  rescue; probe bases include existing-constant dual-use selectors when that
  exposes more indirect-flow replacements. Because each demotion base expands
  into multiple whole-program recompiles, the provider tries only the cheapest
  executable setup literals first and caps the value list; procedure-layout
  demotion bases are limited to call-count and size-ascending layouts, while
  formal address selector aliases are kept out of this demotion set. At the
  final 105-cell boundary the measured `final-layout-constant-demotion-chain`
  also follows replacement preloads through equal-size intermediate artifacts:
  a rejected link is skipped without poisoning the chain, and only a smaller
  independently compiled, static-proof-valid result can replace the incumbent.
- `demote-fractional-constant-selector` — after a constant demotion frees enough
  layout pressure, retries fractional constant target packing on that demoted
  base. This composes the “free a selector register” rescue with the “fractional
  setup constant carries a branch target in its integer part” rescue, and keeps
  the combination only when the full program is smaller.
- `demote-constant-chain-indirect-flow` — repeatedly suppresses setup-enterable
  numeric preloads (depth-limited) and recompiles to keep a non-dynamic register
  free for post-layout indirect-flow rescue.

## 6) Function and call lowering

- `function-call` — lowers a normal call into a short machine form with shared helper and return handling, removing unnecessary call/return steps.
- `function-call-lifting` — lifts direct call sites when safe, simplifying straightforward calls.
- `function-stack-entry-primary` / `function-stack-entry-call` — add a
  secondary stack-argument entry for simple value functions whose single
  `return` expression can be lowered by the generic stack-resident expression
  emitter. It accepts up to four parameters, simple identifier/number call
  arguments, and nested calls to one-argument value functions that are provably
  current-X-only transforms (for example `n * n`, `frac(n)`, or equivalent unary
  transform chains). Unsafe or mixed call sites keep the ordinary register-entry
  ABI.
- `function-current-x-value-call` / `function-current-x-value-inline` — compile
  one-argument value functions whose body is a pure transform of the current X
  without assigning the parameter to a register. This is the general form behind
  compact `square(n) { return n * n }` style helpers.
- `function-stack-entry-nested-call` / `stack-resident-value-pipeline` — keep
  nested current-X value calls inside stack-entry return expressions and evaluate
  two independent stack argument terms through X/Y without materializing either
  term in a register.
- `x-param-proc-entry` — alternative procedure entry through X when cheaper. The
  first assignment may be a direct copy, `param + other`, or a pure expression
  that consumes the single-use parameter from the X register through a
  left-deep/commutative stack-safe expression shape, so the parameter itself
  does not need a storage register. Single-use is scoped to the candidate
  procedure body; unrelated procedures may reuse the same parameter name without
  disabling the lowering.
- `x-param-proc-call` — passes parameters through X with fewer instructions;
  identifier arguments already proved live in X are forwarded without an extra
  recall.
- `x-param-return-decay` receives `value` in X and computes
  `value - int(value * factor / divisor)`. The initial `В↑` preserves
  the value for the final subtraction, even when a register supplies the factor.
- `x-param-return-decay-call` — applies the same X-return pattern at call sites.
- `x-param-stack-stop-risk-read` — compiles a single-argument x-param helper proc shaped as `pause(param); return wrap*( param (op) g(read()) )` so it consumes its argument from X and returns through direct `В/О`, reusing the same generalized stack-stop fusion prepared by `show-read-stack-stop-risk-lowering` (any X-transform intrinsic, binary op, single-digit constant, and outer wrap chain — not only `int(param * (1 + sin(read())))`).
- `x-param-stack-stop-risk-call` — compiles a one-argument call into the matched stake/sin helper procedure by passing its argument in X, based on a strict two-statement body shape (`pause` of the argument source, then `return int(arg * (1 + sin(read())))` in equivalent forms).
- `x-param-stack-stop-risk-inline` — when the same helper has exactly one expression-position call, emits the fused `pause/read/risk` body at that call site and skips the helper procedure, avoiding the `ПП`/`В/О` wrapper while keeping the same stack-stop semantics.
- `x-param-value-function` / `x-param-value-function-call` — compiles a one-argument value function shaped like positive modulo normalization (`value = frac(int(value) / N) * N; if value <= 0 return value + N; return value`) so the argument is consumed from `X` and the result is kept in a hidden scratch plus `X`.
- `x-param-value-call-temp-reuse` — when a nested value-function call must be lifted to protect the MK-61 stack, reuses the same hidden scratch instead of allocating fresh `__mkpro_call_*` temporaries.
- `x-param-value-scratch-store-elision` — skips the caller-side `X->П scratch` after `scratch = normalize(...)` because the X-param value function already updated that scratch internally.
- `proc-call-lowering` — builds procedure calls with return strategy and state handling.
- `proc-return-x-reuse` — avoids rewriting X if it already holds the needed value on return.
- `local-terminal-tail` — shares a tail block for local calls.
- `local-terminal-tail-branch` — shares a branching tail similarly.
- `int-frac-shared-tail` — one common tail for int/frac returns reduces duplication.
- `divmod-pair-fusion` — a quotient sum and matching remainder assignments share each division. Interleaved scalar statements retain their order after fusion. Each pending remainder store must commute with all statements it crosses: reading an already reduced value is allowed, reading the old dividend is not.
- `single-use-producer-forwarding` — extends the shared stack-residency def-use analysis from adjacent temporaries to straight-line expression lifetimes. Independent pure definitions are delayed until their first actual lowering-time recall. The recall path computes the value and records a possible store point without emitting it: a second real recall backpatches the store, while an overwrite first discards it. Thus fused and ordinary consumers participate automatically without relying on conservative call-crossing DSE. No consumer, formula, constant, or game recognizer is involved.
- `function-stack-entry-guarded-return` — extends the stack-argument value-function ABI to pure zero-guarded returns. The guarded parameter is staged at the top of X/Y/Z/T; `== 0` and `!= 0` conditionals preserve the complete entry stack, and both return expressions are lowered independently from that same proved signature. Caller parameter stores and callee recalls disappear without recognizing a formula or application.
- `function-stack-entry-materialized-params` — passes one or two simple function arguments through X/Y and materializes them once in a shared callee prologue when direct stack-expression lowering is unavailable. The two-argument prologue restores X/Y order before the ordinary body, direct tail calls are excluded, and the rewrite is selected only when removed call-site stores exceed the shared prologue cost.
- `function-stack-abi-selection` — represents stack-expression, shared
  register-materialization, stack-through, and guarded stack-SSA entries as one
  typed function ABI family. Each plan records its exact argument order and any
  proved preservation of caller `Y`; whole-program candidates are still ranked
  by final cell count first and the common runtime-cost model only breaks equal
  sizes. This lets later liveness passes consume ABI facts without identifying a
  function, formula, or application. A preserved caller `Y` is deliberately
  weaker than recall equivalence: replacing `П→X` also requires matching `X1`,
  `Z`, and `T`, so consumers must request the complete signature they need.
- `function-stack-through-param` — for a one-parameter function, keeps the entry
  argument in `Y` while an independent pure assignment is evaluated in `X`,
  then feeds both values directly to the return expression. Eligibility is
  derived from ordinary def-use and stack-effect analysis rather than a named
  formula. A post-lowering finite CFG proof starts each rewritten return with
  equal `X` but unknown lower stack and `X2`, models decimal-entry state,
  branches, calls, and cycles, and accepts only when every continuation erases
  the difference before `С/П`, `В/О`, raw interaction, or another observer.
  Unknown flow and alternate entries fail closed. The automatic candidate is
  reported as `stack-through-function-entry`.
- `interprocedural-y-value-forwarding` — composes the same typed stack-entry
  contract with adjacent producer lifetimes. If a one-argument stack-through
  call is proved to consume its argument into one result with the complete
  recall-equivalent `X1/X/Y/Z/T` signature, the caller's previous `X` survives
  in `Y`; a following branch may therefore exchange `X:Y`
  instead of recalling that producer from a register. Transitive source access
  analysis rejects a callee that reads or writes the carried value. The machine
  continuation proof independently tracks the certified `Y` equality through
  nested calls, branches, decimal entry, `X2`, and return-stack flow, while
  ordinary DSE removes the producer store only when no later register path
  needs it. The proof uses only call ABI, def-use, stack effects, and CFG state.
- `function-stack-ssa-guarded-entry` — keeps both parameters of a proved
  zero-guarded value function in stack SSA form. The guard stays in `X`, the
  other parameter in `Y`, and only the branch that cannot consume them directly
  materializes registers. `current-xy-packed-digit-rmw` composes this ABI with
  the generic leading-digit `digit_at`/`digit_set` fusion: after an X2-synced
  store or recall, the leading digit is produced in `X` while a single-use
  binary operand survives in `Y`. Either operand may have supported unary
  transforms and either binary order is handled; unsupported arity, extra
  operands, nested binary trees, stale X2, or an observable caller continuation
  retains the ordinary lowering. No function, formula, constant, or application
  name participates in the proof. The automatic candidate is reported as
  `stack-ssa-function-entry`.
- `function-tail-recursion` — recognizes tail recursion and turns it into a loop.
- `function-tail-call` — converts function tail recursion into a direct jump to entry, skipping the final call.

## 7) Indirect flow, dispatch, and addressing strategies

The translator aggressively evaluates when undocumented/edge MK-61 behavior can be relied on.

- `stable-indirect-flow` — after register-liveness analysis, routes branches/calls through one indirect pointer.
- `indirect-register-flow` — the same for regions where address is in a register and already safe for indirect jump.
- `preloaded-indirect-flow` — preloads selector/address once so multiple indirect jumps become shorter. The post-layout pass is not started for already in-budget programs, but if a program needed indirect-flow rescue it keeps applying all further proved shrinking rewrites instead of stopping at the first result that fits the selected profile's official cell window.
- Empty-stack tail-call/fallthrough rewrites of `ПП proc; БП 00` or `ПП proc; К БП r` targeting 00 are not valid and are not emitted. The real call frame and explicit continuation are retained; ROM regressions pin the difference between physical 00 and empty-return continuation 01.
- `post-layout-stop-tail-reuse` — after preloaded indirect-flow has proved a reusable stop tail, replaces repeated `С/П; loop` tails and direct branches to those shims with one-cell indirect jumps/conditionals to the existing stop tail, retargeting generated selector preloads when deleted cells shift later targets.
- `runtime-indirect-call-flow` — for repeated backward helper calls with legal numeric targets, initializes a dead stable register once at runtime and replaces direct `ПП addr` pairs with one-cell `К ПП r` calls.
- `post-layout-empty-stack-loop-return` — converts a direct `БП` to physical 01 into a one-cell `В/О` when every execution state of the branch carries an empty return stack. The MK-61 sets the program counter to 00 after an empty-stack `В/О` and the next fetched command is the one at physical 01 (the cell at 00 is skipped; pinned by `emulator_vo_empty_continuation_facts`), so the converted command transfers to the same target with the same stack. The pass runs first in the post-layout pipeline, before any selector value or anchor address is solved, so all later layout machinery rebuilds the geometry of the shrunk artifact itself; a deletion is admitted only when every numeric direct operand and every non-symbolic indirect target lies before the erased operand cell (label-typed indirect targets follow the shifted layout through the late binder and the retunable-selector machinery). The converted `В/О` carries the ecosystem-wide `optimized БП 01` marker so later machine-to-IR raises keep modeling its physical-01 continuation. The `empty_stack_loop_return` lowering option manufactures the eligible shape by placing a one-cell `К НОП` entry pad at physical 00 so the main loop head lands on 01. Finalization also amortizes one inserted `В/О@00` across all direct `БП 00` edges proved either reachable only with an empty stack or unreachable in a freshly rebuilt complete CFG; fixed dual-use selector targets are retained by the generic component solver, and only a strictly smaller re-proved artifact is published.
- `post-layout-charged-selector-flow` — runs after every selector charge (including late-bound decimal charges) has been materialized. A flow-sensitive value analysis over the authoritative execution-state graph proves that a stable register holds one exact literal on every path reaching a direct `ПП addr`, `БП addr`, or ordinary X conditional; when that literal decodes to the same backward target and is a fixed point of the selector write-back, the two-cell direct flow becomes its one-cell `К ... r` form. Conditional conversion additionally accounts for the hardware X2 difference: direct conditionals update hidden X2 on fallthrough while indirect conditionals preserve it. A greatest-fixed-point CFG proof requires every changed fallthrough to overwrite X2 before a restore, unknown effect, or external observation; closed preserving SCCs are accepted because the difference cannot escape. `FL0..FL3` remain excluded. Value sources are deliberately narrow (literal preloads, uninterrupted integer digit entry stored via `X->П r`, recalls of tracked registers, `/-/` of a known X, and the machine's own write-back); everything else — arithmetic, fractional entry, indirect stores, manual external entries — poisons the tracked slot. The operand-erasure transaction follows every numeric direct target by executable-item identity and clears stale formal encodings, while symbolic operands continue to follow labels; an address/code overlay whose operand byte is also executable remains immovable. A successful rewrite carries `runtime-charged-selector-consumer` proof metadata into later layouts. A subsequent absolute relayout may keep such a consumer only by preserving its typed target identity at the original physical address and independently re-proving the runtime value flow; ordinary preload rebinding is never assumed for the dynamically written register. Late-bound decimal targets may instead use the common binder to rewrite their charge digits. Unmarked, malformed, out-of-range, arithmetic-dependent, ambiguously joined, or X2-observable charges remain immovable. The callee-hole static gate re-validates each such reuse against its independently derived charge inventory.
- `single-digit-late-bound-selector` — after final layout, contracts a compiler-marked `0N` decimal selector charge to one digit when its target is in physical `00..09`. The fixed-width pair is not shortened speculatively: the exact execution-state graph first proves that the raw `X2` spelling difference (`0N` versus `N`) converges before any restore, display, stop, or other observation. The surviving digit becomes a one-cell late-bound marker, all affected selector charges are rebound after the deletion, and the ordinary absolute component transaction re-proves direct and indirect targets, external entries, data stack, `X2`, indirect memory, setup preloads, and return stack. Arbitrary decimal literals, raw cells, independently entered low digits, and targets outside `00..09` are rejected.
- `stack-entry-decimal-phase` tracks a common open/closed/unknown numeric-entry
  mode alongside stack/X1/X2 equality through exact caller/return contexts.
  A proved direct recall, store or supported call closes entry; the first
  digit then lifts once, and later digits extend the same mantissa. Joins
  retain only a mode common to every incoming path. Enter and unproved
  boundaries remain conservative. ROM tests distinguish a fresh literal from
  Enter-suppressed lift and retain physical X1 as an independent obligation.
- `selector-charge-literal-sinking` moves an ordinary literal input behind a
  shared, compiler-owned decimal selector store instead of restoring that
  input with a stack rotation. The same proved fresh-number entry lets the
  first selector digit replace its explicit stack lift, saving two cells.
  Other callers must prove the displaced input
  dead. Each incoming charge supplies an exact symbolic selector identity;
  the shared stack-equality engine checks all caller/return contexts with
  X1 and X2, and stops using that identity at any possible selector write.
  Independent entries, raw code, physical address contracts, live alternative
  inputs and incomplete indirect facts fail closed. The literal's arithmetic
  and rounding are unchanged. The original selector ABI remains an independent
  incumbent: one regenerated candidate must pass complete finalization and
  re-derive the literal digits, unique producer and every incoming selector's
  stack/X1/X2 convergence from the delivered code. Bypassed literal entries,
  modified digits and missing/duplicated provenance reject the candidate.
  It must beat the incumbent on final size (then runtime cost on a tie), in the same selected
  105/112-cell memory model. A smaller IR alone never authorizes replacement.
  Both explicit transfers and fallthrough into the shared store are supported.
  Zero-cell labels between charge digits and a transfer are not barriers by
  themselves: the exact predecessor graph must exclude independent entries.
  `post-layout-selector-charge-literal-sinking` retries the same proof after
  entry-ABI and tail-layout choices. It preserves the physical address and
  command identity of every indirect destination, as well as external entries,
  return frames and the explicit empty-return policy; it never silently
  changes a preload. Numeric direct targets are carried as opaque identities.
  Every delivered selector entry re-proves the literal and stack/X1/X2
  convergence. Candidates requiring simultaneous selector retuning fail closed
  and remain work for a separate joint-layout transaction.
  Finalization keeps its exploratory candidate separate from the best artifact
  that has passed the complete static proof. A rejected smaller intermediate
  cannot evict that incumbent; later valid closures may still improve it.
  The final entry verifier shares the compiler's explicit empty-return policy
  between the rotation and sunk-literal ABIs.
- `callee-hole-region-final-selection` retains the independently proved
  entry-erasing, entry-preserving and normalized-call-boundary implementations
  of a shared region instead of discarding the latter two solely by IR size.
  The provider records each form's input/output size and opaque decimal-target
  obligations; these are local certificates, not permission to emit unresolved
  addresses. Every selected form still passes exact final layout, selector,
  CFG, stack/X1/X2 and bounded-return verification. The ordinary local-minimum
  policy remains the incumbent. Automatic refinement runs only on a finalized
  over-budget program that already uses shared call-hole regions, considers
  at most three forms on that same option seed, and deduplicates identical
  final-layout inputs before running the expensive placement stages. A larger
  intermediate is allowed; only a smaller final result (or a cheaper equal-size
  result) may replace the incumbent. This is a bounded region-interface
  frontier, not yet an arbitrary joint search over all register assignments
  and region combinations.
- `formal-program-counter-context` keeps the encoded hardware counter separate
  from its physical command identity. Sequential execution follows decimal
  counter carry, including A4 -> A5, B1 -> B2, F9 -> 00 and FA..FF -> 01..06.
  Direct address words are fetched through that counter, so a two-cell command
  can consume its operand from a different physical neighbour at a branch
  boundary. The execution graph records that operand identity and retains
  formal return frames across calls, returns, resumable stops and manual phases.
  Operand ownership includes actual cross-boundary fetches before rejecting
  orphan address words; every fetched target must still resolve. Compiler
  contracts cover typed and opcode-encoded words in both memory profiles.
  The same physical command reached through different formal counters is not
  merged into one execution context. Oversized, not-yet-placed artifacts keep
  their separate linear logical address space. Stock MK-61 has 105 command
  cells (00..A4); the expanded MK61S profile has 112 (00..B1). A5..B1 are
  seven ordinary physical cells only in that expanded profile, not short-side
  aliases. Logical overflow begins at the selected limit and is not physical
  00. Exact indirect aliases are supplied through
  typed `indirect_flow_formal_targets` on the instruction, preserved through
  machine/IR round trips and exposed as `indirectFlowFormalTargets` in JSON.
  An explicit `proved_indirect_formal_targets` map must agree with attached
  metadata, and either representation must project exactly to the complete
  physical target set. Selector lowering and preload retargeting preserve
  noncanonical encodings; ordinary entries retain relocatable logical targets
  before placement. Empty, duplicate, conflicting or stale facts fail closed.
  Stop-tail reuse follows the encoded counter after its prompt rather than
  assuming that the continuation is the next physical cell.
  Finalization and post-inline IR cell erasure reject explicit noncanonical
  direct counters and typed indirect aliases until their physical-only
  analyses can prove encoded-context transport. Identity labels must not erase
  these contracts. Canonical A5..B1 remain eligible in the 112-cell profile;
  an optimizer restricted to stock features cannot borrow that memory.
  An emulator regression pins an FA entry whose physical-only rewrite changes
  a running program into a terminal stop.
  Emulator contracts cover short/long/super-dark entries, hexadecimal low
  digits, split jump/call words, saved return counters and manual continuation.

- `post-layout-execution-context-transport` compares rooted pairs of exact
  execution states rather than sets projected to physical command addresses.
  Edges retain taken/fallthrough direction, call/return/resume kind and the
  encoded selector alternative. Address-word identities, caller continuations
  and manual-entry labels follow the command relocation. Multiple encodings
  of one physical indirect target cannot be freely permuted: a caller must
  supply any non-identity selector transport from its separate data/preload
  proof. A single forced entry may change side branch when all continuations
  agree, including returns through different formal counters. Pair exploration
  is deterministic and bounded; missing, contradictory or unmatched evidence
  rejects the rewrite. This CFG proof complements, not replaces, data-stack,
  X2 and raw return-address observation proofs. Error-padding overlays use
  this transport while retaining their instruction-effect and padding checks.
  Tests pin the B1/06 projection counterexample, safe side-entry and saved-frame
  changes, branch direction, explicit selector remapping and logical-to-physical
  placement at the selected 105- or 112-cell limit. Cross-profile graph
  comparisons are rejected; expanded-memory CFG contracts separately cover
  A5..B1, boundary calls, resumable stops and single-cell error padding.
- `helper-invariant-recall-hoist` — after all layout and selector-flow rewrites, moves a direct-register recall common to every direct `ПП` or proved single-target `К ПП` call into a straight-line helper. A recall immediately before a call may also move to the helper tail when the return is consumed at once by commutative `К И`/`К ИЛИ`; mixed before-call and after-return sites then share the same tail recall. The symbolic pair proof validates the operand permutation rather than relying on source order. Noncommutative or otherwise observable continuations retain the root form or fail closed. A bounded relational CFG proof covers `X/Y/Z/T`, `X2`, registers, branches, loops, exact call targets, and the return stack. Unknown control flow, an unequal observed operand, live `X2`, opaque memory, or an unproved target rejects the candidate. Ordinary numeric direct operands follow the surviving command identity; formal/dark/dual-use targets keep their byte and physical address, replacing only the minimum required removed recalls with semantic `К НОП` padding. Late decimal selector charges are rebound after a winning rewrite. The transformation is source- and helper-name-independent and remains eligible only when the final artifact is smaller.
- `early-helper-invariant-recall-hoist` runs the same complete-call-set and
  relational stack/X2 proof on typed IR before physical layout. Symbolic
  indirect targets follow labels; already numeric indirect targets and
  numeric/formal direct operands remain fixed and are admitted only when the
  final proof preserves their exact physical target. Moving a repeated recall
  at this stage can avoid padding that would be mandatory after addresses are
  frozen. The later post-layout form remains the fallback for candidates that
  need authoritative layout facts.
- `compiler-padding-relayout` — finalization may erase one compiler-owned `К НОП` carrying either fixed-target-hoist or natural-component-layout padding provenance. Numeric direct operands and typed indirect-flow metadata are retargeted in physical address space before rebuilding the intermediate CFG; executable address/code overlays remain immovable. The existing absolute component solver then preserves every non-retunable selector target, runtime-charged target, external entry, stack/X2 state, indirect-memory identity, and return-stack transition. The candidate is published only when the complete transaction is strictly smaller; otherwise the padding remains in place.
- `preloaded-super-dark-flow` — super-dark path with a preloaded indirect target.
- `super-dark-address-code-overlay` — compares ordinary post-layout indirect
  flow with the composed candidate `address-code-overlay` followed by
  super-dark flow. The composed layout is selected only when it contains a
  proved `preloaded-super-dark-flow` rewrite and is strictly smaller than the
  ordinary candidate. An overlaid address operand carries both `address` and
  `exec` roles through the MachineItem→IR→layout round trip, allowing the final
  FA..FF verifier to prove that continuation cells 01..06 really execute that
  physical byte. After indirect-flow relayout, every overlay artifact is checked
  again: the final address byte must still decode to the exact mnemonic that was
  removed, not merely remain executable. The regression fixture measures 55→54
  cells with ordinary indirect flow and 55→53 with the composed packing.
- `error-padding-code-overlay` — retains the mandatory physical cell skipped by
  a typed resumable `ЕГГ0Г`, but may replace its inert `К НОП` with a separately
  addressed one-cell `В/О` and delete the old return cell. The source entry must
  have no linear fallthrough. Direct/indirect targets and selector preloads are
  rebound by the same infrastructure as `address-code-overlay`; the candidate
  is kept only when final command identities, concrete addresses, CFG edges,
  stack/X2 opcode effects, resumable continuation, and every return-stack state
  match after relocation.
- `computed-dispatch` — for eligible exhaustive match trees, emits one computed `К БП r` path using the solved affine mapping between selector value and case target instead of full branch chains.
- `indirect-incdec-counter` — lowers a unit `x++`/`x--` through the indirect pre-increment (R4..R6) or pre-decrement (R0..R3) side effect of `К П->X r`. Unit increments are allowed for any proved nonnegative counter because the incidental recalled `X` value is discarded. Unit decrements are allowed when the source range proves the pre-decrement input is positive; the speculative `indirect-underflow-decrement` candidate also allows them when backward control-flow proves the possible zero-underflow sentinel reaches a terminal nonpositive guard before any observable read/write of the decremented value. That proof scans loop bodies and single-use procedure bodies, but a read of the counter before the guard remains a barrier.
- `indirect-underflow-decrement` — extends the same R0..R3 pre-decrement fact to fused underflow guards by using `К П->X r` for the mutation and a direct `П->X r` for the observable `< 0` test; stored-input pause/read variants restore the input from its register afterward.
- `r0-indirect-counter` — uses R0 as a readable counter/switch for jump dispatch where provably safe.
- `indirect-memory-table` — builds a compact address table in memory and jumps by index.
- `indirect-memory-alias-selector` — lets indexed-bank lowering use non-linear register aliases from the two-digit indirect-memory table, including negative selector values after a full per-bank-element proof, when that removes selector arithmetic or an allocated selector scratch.
- `indexed-packed-row-table` — stores packed rows/cells in an addressable table for dense display access.
- `coord-list-scaled-read` — reads coordinates via scaled index, removing runtime decode work.
- `coord-list-scaled-decimal-storage` — same as above but decimal form, using fewer cells.
- `fractional-indirect-addressing` — allows indirect access through fractional address arithmetic when proofs are available, including direct `bank[int(selector)]` memory selectors.
- `indirect-selector-integer-part-reuse` — after a proved `bank[int(selector)]` indirect-memory access through a stable `R7..Re` selector, tracks that the selector register now holds the truncated integer part and deletes a later redundant `П->X selector; К [x]` pair's `К [x]` cell. The pass requires the proof marker emitted by fractional indexed lowering; unmarked hex, negative, or otherwise opaque indirect selectors are left alone.
- `destructive-selector-operand-order` — when a commutative expression has one operand that can use direct `bank[int(selector)]` indirect addressing and the other operand still needs the same selector's fractional tail, schedules the fractional operand first so the MK-61 selector mutation happens only after that tail is safely on the stack.
- `r0-fractional-sentinel` — uses a fractional-state sentinel in R0 to steer tables and to replace proved direct flow to address 99 (`БП`, `ПП`, or `F x?0`, numeric or post-layout label-resolved) with one-cell `К БП/К ПП/К x?0 0` when the R0 mutation is dead. The R0-fractional proof is preserved through unrelated indirect memory operations, but not through indirect flow.
- `super-dark-dispatch` — enables FA..FF range routing for shorter jumps with strictly valid address neighborhoods.
- `sign-toggled-selector` — the natural-target component layout may admit a
  stable `R7..Re` selector register that *is* written at runtime, when every
  write is the exact uninterruptible triple `П->X r; /-/; X->П r` (proved on
  the execution-state graph), both signed spellings decode to the same flow
  target, and both are fixed points of the machine's selector write-back
  (eight-digit magnitudes such as `±99999999` -> `99`). This lets one register
  carry a runtime-toggled data sign and still anchor indirect flow. Two-target
  sign selectors (`+5` -> `05` / `-5` -> `95`) are rejected as unsound: the
  first negative-phase access rewrites the register to its nine-padded form
  and permanently changes the positive-phase decode (see
  `docs/14-indirect-addressing.md` and the pinned write-back emulator fact).

## 8) Spatial and coordinate-list optimization family

- `setup-coord-list-indirect-random-unique` — builds random-unique coordinate lists via indirect access to save layout.
- `coord-list-line-count-formatted-report-fusion` — merges line-count report construction with subsequent output.
- `coord-list-line-count-formatted-report-body` — extracts a shared report body for reuse.
- `coord-list-fused-formatted-report-body` — joins multiple report-building stages into one sequence.
- `coord-list-scaled-read` — reads coordinates in scaled form to reduce index-recompute instructions.
- `coord-list-scaled-decimal-storage` — stores scaled declared lists in compact decimal form.
- `spatial-count-hit-helper` — extracts a helper for bulk hit counting.
- `spatial-hit-inline` — inlines the hot “hit” count case directly, removing extra calls.
- `spatial-count-fl-loop` — unrolls a short fractional-loop hit counter over lines/tiles locally.
- `spatial-line-count-helper` — one shared helper counts a long line by index.
- `spatial-line-count-helper-call` — inlines or dispatches to `spatial-line-count-helper` based on profile.
- `spatial-line-progression-helper` — generalizes line/progression movement into its own compute block.
- `spatial-line-progression-helper-call` — replaces repeated line-progression loops with a ready helper call.
- `spatial-sum-loop-helper` — extracts a shared summation loop if it appears in multiple sites.
- `spatial-sum-loop-helper-call` — turns repeated complex sum loops into one shared call.
- `spatial-hit-bit-mask-helper-reuse` — reuses a prepared bit-mask for hit helper paths.
- `spatial-neighbor-count-unroll` — unrolls small neighbor counting directly when it is shorter than a call.
- `bit-set-mask-cse` — removes repeated bit-mask calculations for identical coordinates.
- `single-bit-mask-op` — materializes a single-bit mask in scratch once, then applies `К ИНВ`, `К ∧`, or `К ∨` style operations.
- `bit-mask-helper` — emits shared helper routines that build bit masks from indices once per scratch register. The helper treats the packed-mask literal steps as X2-sensitive stack literals: helper-only preloaded constants can replace selected `В↑; digit` pairs only where emulator tests prove the stack effect is equivalent, while ordinary one-digit expression literals ignore those preloads.
- `bit-mask-helper-call` — routes repeated `bit_mask` construction through existing helper labels instead of recompiling.
- `bit-mask-quotient-reuse` — reuses previously computed quotients/parts for mask generation.
- `grid-cell-mask-cse` — removes repeated 4x4 packed grid cell-mask calculations for adjacent membership/set operations.
- `cell-mask-occupied-test-set` — reports the source-shaped `cell_mask(x, y)` specialization of `bit-or-test-and-set-branch`: the freshly returned packed cell mask is consumed directly for occupied-cell membership, immediate `К∨` update, and retry branching without spilling the mask state field.
- `packed-grid-line-bank-registers` — when a `packed[1..4]` state bank is
  proved to feed packed-grid line helpers (`packed_add`, `packed_digit`, or
  `packed_score`), allocator places the four elements at `R4..R7`. This keeps
  `R1/R2` available for counted search loops while matching the original
  Anvarov-style four-line register layout without adding user-visible register
  hints.
- `indexed-packed-pow10-delta` — updates a dynamically indexed packed digit bank by a `pow10(...)` term without recompiling the whole self-update expression.

## 9) Display lowering strategy (largest semantic-sensitive area)

Display rewrites are separated into strategy selection + body lowering.

- `display-strategy-selection` — chooses the best output mode: packed, display-byte, literal splice, or shared helper.
- `display-expression-materialization` — prepares expressions for the display node so they can be compacted faster.
- `residual-display-materialization-elision` — keeps a single-expression display inline when every use is the first false-branch consumer of a matched residual guarded update, so the branch-X residual can be shown without allocating a temporary display register.
- `display-expression-materialization helper family` — adds temporary helper nodes only when there is a gain.
- `screen-text-lowering` — turns ordinary text blocks into minimal MK-61 instruction sequences.
- `screen-text-literal-first-splice` — optimizes the first segment of a text literal separately.
- `screen-text-literal-preload` — preloads a literal early so it is not treated as a runtime-computed path.
- `screen-decimal-literal-lowering` — prints decimal literals using a dedicated short scheme.
- `screen-leading-zero-hex-lowering` — removes extra leading zeros in hexadecimal output.
- `screen-sign-digit-literal-lowering` — prints sign + digit through a compact form.
- `screen-zero-digit-tail-lowering` — efficiently processes trailing zero digits in numeric strings.
- `screen-error-literal-lowering` — emits common errors/codes through a short output path.
- `screen-video-literal-helper` — lifts video/text literals into a reusable helper for repeated use.
- `screen-video-literal-helper-call` — calls `screen-video-literal-helper` instead of re-expanding the template.
- `packed-display-storage-reuse` — reuses already-packed storage for display output.
- `packed-display-helper` — extracts repeated packed display format into one helper.
- `packed-display-helper-call` — replaces repeated code with a call to that helper.
- `packed-display-lowering` — base path for packed numeric rendering.
- `display-byte-x2-lowering` — uses X2 extension for simplified byte-packet output.
- `display-byte-mask-lowering` — applies masking for byte-template output.
- `display-byte-variable-mask-lowering` — supports variable masks to avoid unnecessary branches.
- `display-byte-helper` — prepares a shared helper for frequent `display-byte` patterns.
- `display-byte-helper-call` — calls `display-byte-helper` when available.
- `floor-packed-row-display` — merges `floor` + packed-row into one short path.
- `floor-packed-row-expression-display` — same for expressions where floor comes from an expression.
- `formatted-coord-report-lowering` — compact output for formatted-coordinate reports. The recognizer now captures any `<literal> cell:width <literal> bearing:width` report shape and gates it on a verified layout descriptor (`VERIFIED_COORD_REPORT_FORMATS`): the video mask, the cell-scale exponent, and the video-anchor exponent are all read from that descriptor instead of scattered constants. The mask and exponents are hardware-fitted to the exact separators and field widths, so only on-hardware-verified layouts (currently the `--CC--N` screen: prefix `--`, cell width 2, separator `--`, bearing width 1, mask `8,-00--_`) lower through the video path; any other shape falls back to the generic per-item display lowering. Adding a new report layout is a data-only entry once its mask is verified.
- `formatted-coord-report-packed-body` — compresses report body into packed format.
- `display-decimal-literal-field` — prints a single integer field in decimal mode without extra parsing.
- `display-literal-first-digit-reuse` — reuses the first digit already printed in the template.
- `display-literal-minus-source-reuse` — reuses the source for minus/sign output.
- `display-current-x-reuse` — uses current X as display source and avoids extra transfers.
- `display-stack-reuse` — reuses terminal X stack usage in display and removes redundant jumps.
- `show-sequence-helper` — shared helper for typical `pause(...)` sequences.
- `show-sequence-helper-call` — calls the shared helper instead of duplicating pause blocks.
- `decimal-point-display` — renders fixed-point decimal layouts like `pause(x, ".", frac)` by building fractional digits and dividing by 10^width.
- `display-byte` strategies (`display-byte-*`) are applied only with `display-bytes` flag; otherwise a safe fallback is used.

## 10) Random and numeric helpers

- `random-range-lowering` — shortens random value generation within a range into shorter microcode.
- `int-random-range-lowering` uses `x - frac(x)` to truncate a random draw.
  Using `К [x]` here can trap the MK-61 generator in a short cycle. The
  compiler follows draws through stores and calls. Other values still use
  `К [x]`. The [language reference](13-mk-pro-language.md) describes the
  exception for programs that always feed the full previous draw back into Y.
- `prior-random-stack-reuse` keeps the previous draw on the stack when
  a pure expression needs both draws.
- `random-cell-helper` — extracts shared random-cell handling into one helper.
- `random-cell-helper-call` — calls the extracted helper instead of repeating logic.
- `coord-list-scaled-read` — in random coordinate paths, reduces table-unfold cost.
- `remainder-fraction-lowering` — chooses compact modulo paths through fraction operations. Shortcuts that depend on the dividend's range require bounds that still hold after updates, calls and loop iterations.

## 11) Arithmetic and operator normalization

- `small-set-primitive-lowering` — replaces small multi-way boolean/state sets with dense arithmetic chains.
- `packed-grid-primitive-lowering` — maps packed grid and digit helper operations into bit masks and add/sub-style forms. For `grid_norm(value[, width])` and `grid_wrap`, the compiler truncates the input to an integer `n`. If the width divides 10 or 100, shifting the decimal point exposes the low digits without a scratch register. At width four the exact calculation is `(frac((frac(n / 100) - 1) * 25) + 1) * 4`. Subtracting one keeps the intermediate negative for either sign of `n`, so a zero remainder maps to four. For other widths the general path saves the truncated dividend `n` and computes `n - int(n / width) * width`. It adds the width once for a nonpositive remainder. This keeps the result integral even when the fractional digits of `n / width` exceed the mantissa. The compiler can emit one local body (`signed-grid-normalization-inline`) or share a body taking X (`signed-grid-normalization-helper-call`). A user function that explicitly computes a fractional remainder keeps the rounded quotient. Only a proof of the complete expression permits sharing that calculation, with a separate body for each width and rounding rule. `finite-domain-grid-normalization` uses the shared flow-sensitive expression-domain proof for every call of a literal width. When the width has a terminating decimal reciprocal and every integral input keeps `n + width - 1` nonnegative and all MK-61 intermediates exact, it emits the branchless identity `frac((n + width - 1) / width) * width + 1`; an unknown call, a missed call-site count, a nonterminating reciprocal, or one out-of-range path retains the universal signed body. The admitted interval is also attached to helper-alias proofs, so the short body cannot be retargeted from a caller outside its proven domain. The right-diagonal fold (`+ width`) and other structural square-board helpers remain width-parametric and default to four. The fractional cell-mask packing constant (`10^x + floor(10^(y * K_width))`) is hardware-fitted per width — its digits encode each row's collision-free nibble offsets — so it lives in a verified width-keyed table (`cellMaskRowConstant`) with only the on-hardware-verified `width: 4` entry. Ordinary membership/update operations for exact `board grid(1..4, 1..4)` `cells(...)` collections are lowered through this verified `cell_mask(x, y)` family instead of the generic zero-based `bit_mask(index)` helper; other board shapes stay on their existing paths unless their packed mask constants are separately verified. Other widths derive their structural macros automatically but require a verified fractional constant before they can lower (`cell_mask` refuses to fabricate one), the same honest limit as the decimal-series emitter.
- `packed-digit-rmw-fusion` / `leading-digit-x2-lowering` — recognizes a pure packed-decimal read-modify-write dataflow, `digit_set(value, index, transform(digit_at(value, index)))`, independently of source names, functions, or surrounding game logic. The first implementation requires exactly one digit read, a physical register-backed `value`, and proof that both index expressions denote the decimal width of that value; commuted `1 + int(lg(value))` and `int(lg(value)) + 1` forms are equivalent under that proof. A forced `П->X value` establishes the hidden X2 source before each inline `<->; F reverse; ВП` sequence, first extracting and then replacing the leading digit. Computed and stack-only values, a different index, additional digit reads, or an impure transform retain the ordinary macro expansion. The source `lg(value)` domain remains authoritative: this lowering does not broaden behavior to zero or negative inputs that make the source expression invalid.
- `packed-digit-permutation-fusion` — recognizes a pure sum that places every decimal digit `1..N` of one register-backed value into the reverse `10^(N-i)` position. For widths 3–8 it emits one extraction/accumulation loop through a dedicated logical counter constrained to `R0–R3`; ordinary liveness and interference coloring may share that counter only with values that are dead across the loop. The matcher accepts reordered additive terms, commuted multiplication, and compile-time constant factors, but rejects gaps, duplicate digits or positions, mixed sources, nonconstant indexes and weights, and non-reversal mappings.
- `bounded-decimal-tuple-pack` — packs two to four declaratively bounded, nonnegative integer scalars (`flag`, `counter`, or `range`) into fixed-width decimal fields. Besides constant self-updates it supports full replacement assignments by updating only the selected field. Raw outputs, interactive reads, negative or over-wide domains, ambiguous multiple reads, display-format-sensitive values, and assignments depending on another member of the same tuple fail closed. Automatic candidate discovery first asks the ordinary CFG liveness coalescer whether all members can already occupy one register; such tuples are discarded, while the remaining proof-valid forms still have to win the final emitted-cell comparison.
- `packed-score-stack-helper` — when `packed_score(value, index, center)` appears at least three times, lowering emits one shared stack helper for the packed-line scoring kernel. Call sites load `value` and `index`, then call the helper, which performs `10^index`, division, fractional extraction, centering around `0.41200076`, and squaring. This shares the arithmetic across different line/index arguments without depending on a specific game or procedure layout. Sum/assignment accumulator lowering accepts stack-preserving `value` and `index` expressions such as `a + b` or `x + y - 1`, not only direct register/literal loads, when the same stack analysis proves that the previous `X` remains in `Y` under the computed argument. Expression accumulation recognizes both binary `+` trees and explicit `sum(...)` calls, so `sum(base, packed_score(...), packed_score(...), ...)` uses the same accumulator pipeline instead of becoming ordinary standalone helper calls. Expression and statement-sequence accumulation can start either from an additive initial expression such as `base + packed_score(...) + ...`, an explicit zero/assignment, or an existing state value in `score += packed_score(...)`, nested `score = score + packed_score(...) + ...`, or `score = sum(score, bonus, packed_score(...), ...)`, so repeated updates do not need to store and recall `score` between terms. The sequence recognizer treats the state value as a single bare additive term inside a `+`/`sum(...)` tree, and folds any other stack-preserving non-`packed_score` addends from the start or continuation statements into the initial accumulator, which lets self-referential assignments and updates feed a direct consumer without forcing an intermediate store. `x-param-packed-score-accumulate` extends the same helper when an X-parameter procedure has just returned the needed index in `X` and the accumulator is still live under it: the line value is loaded, `X↔Y` restores the helper argument order, and the helper result is added to the stack-resident accumulator without recalling it. When the line value is a stack-preserving expression and the X-parameter index producer preserves the caller stack, `x-param-packed-score-line-stack-accumulate` loads the line value before producing the index, so the helper entry already has `X=index`, `Y=line`, and the accumulator below them; this handles computed line values such as `line_base + offset`. The same returned-index tail can fold one stack-preserving initial addend in forms like `score += sum(bonus, packed_score(...))` or `score = sum(score, bonus, packed_score(...))` before parking the line/index, without falling back to the standalone helper. If enough returned-index tails are present, the same eligibility scan enables the accumulator helper for them too, so the helper consumes the parked accumulator directly and no separate `+` cell is emitted at those call sites. The X-parameter argument can be a small stack-preserving arithmetic chain such as `x + y - 1`, not only a single binary operation; the stack-only proof and code generator use the same recognizer so registerless temporaries are kept only when the lowering can actually preserve the caller accumulator in `Y`. Candidate search may also retain an otherwise-inline one-use procedure long enough for the generic paired `a+b`/`a-b` returned-index tail to form; the ordinary inline artifact remains a sibling and the out-of-line form wins only after complete final-layout size comparison.
- `stack-only-state-field` — proves source-level values whose every access is consumed by stack-current lowering, X-parameter/Y-carried packed updates, X-parameter packed-score accumulation, or a returned-value `max0(candidate, best)` tie-update branch. Declared state fields keep the historical proof set; local assignment and read temporaries can also become registerless when a proven stack-carried producer feeds the next consumer. Fused `pause; read` temporaries use this registerless path only under physical-register pressure, since removing the store can require an equivalent separator cell before a following digit. Such a value remains a source-level name but receives no MK-61 register; assignments/read stops leave the value in `X`, procedure return tracking carries it to the caller, and any uncovered memory read/store prevents the proof. Covered reads alone are not enough: at least one covered assignment, read, or return producer must exist, so an initialized state field used as a packed-index input still keeps storage unless the stack path actually supplies it. The packed-score proof also follows the common shape where an X-parameter helper such as a normalizer returns an index in `X` while the accumulator survives in `Y`. This frees registers for higher-value constants such as packed win masks without changing source-visible state.
- `x-param-y-stack-stored-entry` / `x-param-y-stack-multi-entry` — optional size-rescue layout for procedures whose X parameter is copied into state and whose next packed update consumes another value carried on the stack. The ordinary entry still accepts `X=parameter, Y=packed-index`; the candidate also emits a secondary entry after the parameter store and swap. Call sites that can safely store the parameter first and then produce the packed index in `X` jump to that secondary entry (`x-param-y-stack-stored-entry-call`). The paired `indexed-packed-x-stack-pow10-delta` lowering performs the packed digit update from an index already in `X`, without the normal `X↔Y`; terminal packed fractional-report tails can now expose the same secondary entry and continue into the `indexed-packed-fractional-report-x2-tail` restore path. This is not enabled unconditionally: the extra label and changed addresses can lose more indirect-flow packing than the local prologue skip saves, so full-program candidate selection decides whether to keep it.
- `predecrement-indexed-stacked-value-update` preserves the indexed bank's proved physical target range on its final indirect store. Fractional/preloaded indirect-flow selectors may therefore share the resulting layout only when the final static proof shows that every annotated store target is disjoint from every selector register. Missing target metadata and real overlaps remain hard rejections; no game, bank name, or constant is recognized.
- `expression-helper-single-x-entry` is the narrow alternative to a full X/Y/Z/T helper ABI. When a shared expression reads a register value exactly once and every selected call can leave that value in X, the helper consumes X directly and omits its local `П->X`. Before emission, `expression-helper-single-x-whole-program-plan` intersects the zero-copy inputs proved at every occurrence in the main block and all procedures; it commits a primary ABI only when the observed occurrence count exactly matches the global expression-use count. Two adjacent independent assignments may be reordered so the selected value is produced last, using the same purity, cross-dependency, and previous-X-as-Y proofs as local stack forwarding. A single stored assignment immediately followed by an assignment/update can feed the same ABI directly. Persistent stores are retained unless ordinary liveness proves them dead. Uncovered, nested, or incompatible occurrences reject the global plan and retain the existing regular or mixed helper ABI, while final proved size still decides whether the candidate wins.
- `indexed-packed-bit-report-branch` — fuses an indexed packed digit update followed by a terminal `bit_and(updated, mask) != neutral` report. The indexed store leaves the updated packed value in X, so the branch can apply the mask directly, compare to the neutral marker, and reconstruct the report from the residual instead of recalling the same indexed cell through a helper.
- `indexed-packed-fractional-report-branch` — same packed-update/report fusion for source-shaped predicates of the form `frac(bit_and(updated, mask)) != 0`. The branch tests the fractional marker with `К{x}` while keeping the full masked report on the stack, then restores it with `F reverse` for the terminal display. This matches compact MK listings that use the fractional part as the win predicate while still showing the full packed report. `indexed-packed-fractional-report-x2-tail` is the terminal X-parameter/Y-stack variant: when the zero path is only a procedure return and the indexed selector is already a physical indirect register, the compiler branches directly to the halt path so `.` can restore the masked report from X2 and the false path emits only `В/О`.
- `bit-or-test-and-set-branch` — fuses `temp = mask; if bit_and(set, temp) != 0 { ... } else { set = bit_or(set, temp); ... }` into the original MK-style test-and-set shape. The compiler computes `new = bit_or(set, mask)`, stores it immediately, and compares old/new through the stack, avoiding the temporary spill and the second set update. It fires only for explicit `bit_or` updates and pure mask expressions, so arithmetic `+=` updates keep their decimal-carry semantics.
- `reciprocal-division-lowering` — lowers `1 / x`-form divisions into `F 1/x` after evaluating the right side once.
- `arithmetic-if-update` — turns conditional updates into arithmetic form instead of branching, including comparison-mask trial forms such as `1 - sign(abs(x - c))` in the speculative whole-program variant.
- `arithmetic-if-conditional-move` — replaces conditional `move`/copy with arithmetic form.
- `arithmetic-if-sign-toggle` — routes sign handling through arithmetic when it shortens branches.
- `arithmetic-if-abs` — converts absolute value to branchless arithmetic.
- `arithmetic-if-max` — computes max using a branchless path.
- `arithmetic-if-min` — computes min using a branchless path.
- `min-via-max-lowering` computes `min0(a, b)` as `-max0(-a, -b)`. Both hardware forms return zero if either operand is zero.
- `range-proven-minmax` selects the corresponding hardware form for `max` or `min` when a zero operand is impossible or would already be the correct result. Each potentially zero operand is checked against the sign of the other.
- `quirk-free-minmax-lowering` evaluates each operand once. A comparison with literal zero only needs a sign test and `Cx`. In the general case the compiler tests the difference and recovers the right operand from X1.
- `one-step-integer-clamp` recognizes `min(max(v, 1), U)` for a positive integer upper bound and a proven integer input in `0..U+1`. After `К max`, Y still holds `v` and X1 holds `U`. The sequence `К max`, `F Вx`, `-`, `К ЗН`, `-` computes `v - sign(max0(v, U) - U)`. This maps 0 to 1 and U+1 to U while preserving the interior.
- `pow-square-lowering` — rewrites `pow(x, 2)` into `F x^2`.
- `pow10-opcode-lowering` — rewrites `pow(10, n)` into `F 10^x`.
- `square-expression-lowering` — rewrites pure repeated multiplication `x * x` into `F x^2`.
- `arithmetic-if-double-clamp` — special double-check clamp in one arithmetic template.
- `arithmetic-if-comparison-mask` — builds comparison masks without explicit `if`.
- `arithmetic-if-comparison-update` — speculative companion for guarded
  `+=`/`-=` updates: a comparison is converted to an arithmetic mask even when
  the local estimate prefers a branch, but the candidate is adopted only after
  whole-layout selection proves a shrink.
- `arithmetic-if-boolean-algebra` — lowers complex boolean comparisons into masks and arithmetic.
- `hex-mantissa-arithmetic` — simplifies hex mantissa operations, lowering instruction count.
- `negative-zero-threshold-selector` — threshold check for `-0`/`0` when it reduces branches.
- `decimal-series-lowering` — emits a hand-tuned, hardware-verified decimal recurrence listing for a factorial-like `decimal_series` declaration. The parser now reads `digits` and `counterStart` from the source (no longer hardcoding `counterStart = 65`), and the emitter looks the pair up in a `VERIFIED_DECIMAL_SERIES_LISTINGS` table keyed by `(digits, counterStart)`. Each entry carries its full validated byte sequence — these recurrences are hand-tuned for the MK-61 and cannot be derived parametrically, so an unverified pair fails with a clear diagnostic that lists the verified pairs rather than fabricating bytes. The `(94, 65)` listing is currently the sole verified entry; adding another precision is a data-only table addition once its sequence is validated on hardware. **Note:** this is recognition/structure cleanup, not a true byte-level generalization — the recurrence bytes still come from a verified table, by design.

## 12) Register allocation and liveness-driven memory trims

- `interprocedural-value-propagation` — propagates known constants/values across function calls.
- `interprocedural-dead-store` — removes writes to cells not read beyond procedure boundaries.
- `elideXParamReturnStateFields` — removes unused X return-state fields and reduces memory.
- `x-param-value-state-elision` — removes parser-created parameter state fields for matched X-param value functions when that parameter is not read outside the function body.
- `elide`-style elimination patterns — remove intermediate bookkeeping artifacts when no longer needed.
- `constant-synthesis` — synthesizes reusable constants in minimally short ways. Exact positive powers of ten can be built as `exponent; F 10^x` when that beats digit entry, both in main code and setup preloads.
- `preloaded-constant` — preloads constants when cheaper than recomputing each time.
- `const-inline` — expands program-level `const` names at use sites before register allocation; literals then follow the usual `preloaded-constant` / inline digit cost model.
- `auto-preload-initial-state` — moves required startup cells into setup so main code is shorter.
- `preloaded-indirect-flow` — enables indexed writes via preloaded selector.
- `preincrement-indexed-store` — uses preincrement semantics for indexed stores where profitable.
- `register-coalesce` — builds a CFG liveness/interference graph and coalesces
  registers only when their values cannot overlap. Direct definitions,
  multi-target/unknown indirect memory, calls and returns, loops, manual resume
  points, and the pre-decrement/pre-increment mutation of indirect selectors
  `R0..R6` participate in the proof. Unknown or unresolved control flow is a
  full-register barrier, and liveness runs to a true fixed point rather than a
  bounded number of sweeps.
- Compiler-generated indirect recalls used only for an `R0..R6` selector
  mutation carry a typed discarded-result fact: liveness retains the selector
  read/write while avoiding a false dependency on the unobserved memory value.
- The source-level allocator tracks logical identities independently of their
  provisional physical slots. Therefore it can reuse an entry/address register
  after its last read for any number of values whose first write occurs later;
  it is not limited to one overflow register or one pairwise merge. Raw hardware
  accesses are precolored anchors, fixed selector/loop constraints remain hard,
  and preferred register hints affect only listing stability. The exact coloring
  is followed by a fresh source lowering and a second interference check of the
  actual assignment. Register reports and setup preloads are regenerated;
  entry preload ownership is preserved, and observable setup actions are not
  discarded. A standard `mk61` result can use only `R0..Re`; `Rf` remains
  available only under `feature mk61s-mini-expand`.
- `copy-coalesce` — removes redundant copy writes between registers.
- `last-x-reuse` — avoids `P->X` when X already holds the needed value and the
  recall is not an X2-sync boundary for `.`/`/-/`/`ВП` before the next X2-affecting
  op, including direct `В/О` returns, and its stack lift cannot reach a
  downstream stack consumer through direct or proved-indirect flow. The X-held-value proof
  is seeded by direct stores and by proved indirect stores, including mutating
  `R0..R6` indirect stores because the store and its selector side effect are
  kept, by kept direct/stable recalls, and is preserved by documented empty
  operators `К НОП`/`К 1`/`К 2` plus unreferenced compiler marker labels. X2
  decimal register-memory, decimal `preload const` metadata, and structural
  hex/super shape-memory can also seed the proof when the current X was rebuilt
  as the same concrete decimal value or display shape stored in the recalled
  register. Structural shapes are used only as visible-X equality evidence; they
  do not make `.`/`/-/` restores dot-safe.
  Labels targeted by string flow, numeric-address flow, proved indirect flow,
  procedure starts, or any unknown indirect flow are treated as entry barriers.
  The sync guard is X2-register-aware: if dataflow proves X2 already
  contains the same register value, or the same concrete decimal value from
  register-memory, and the removed recall is not the immediate
  previous-command context consumed by `.`/`/-/`/`ВП`, the recall can be removed as a
  redundant re-sync. The same removable-recall proof covers stable indirect
  `К П->X R7..Re` with a proved `indirect-memory-target`, but not mutating
  `R0..R6` selectors.
- `pre-shift-stack-lift` — removes `В↑` before any proved stack-shifting
  producer (`П->X`, `К П->X`, `F pi`, or another `В↑`), even through
  stack-preserving labels, stores, address bytes, and plain stack-neutral
  commands, when the producer already supplies the current X in Y and the
  shared stack-difference proof shows the extra Z/T difference cannot reach a
  later consumer. The gap may include a direct conditional, counted-loop,
  proved-indirect conditional fallthrough, a linear `В/О` return, or a direct/proved-indirect
  `ПП` helper chain whose `В/О` return itself syncs the same X
  into X2, when both the call-return-aware CFG stack proof and the X2-restore
  exposure proof show that skipped or downstream edges cannot observe the
  removed sync/lift. Such `ПП` helpers must
  reach `В/О` through nested return-helper calls and only stack-preserving
  commands; stack consumers, X2 restores, recursive helper cycles, and other
  entry labels keep the call as a barrier.
  The same
  proof also removes `В↑` before a hard X/X2 overwrite such as `Cx` when the
  lift's Y value cannot reach any later stack consumer, or before a plain
  X-preserving X2 sync such as `F0`..`FF` when that sync replaces the removed
  lift's X2 update and the stack lift is dead. It also removes `В↑` immediately
  before a semantic terminal `halt`: `С/П` syncs the same X into X2 and the
  source-level halt has no resumable continuation where the shifted stack could
  be observed. Resumable `pause`/`ask` stops are not treated this way. A
  `В↑` after any proved
  stack-lift + X2-sync producer (`П->X`, proved stable `К П->X`, or another
  `В↑`), after a plain X-preserving X2 sync (`F0`..`FF`), after a hard
  X/X2 overwrite such as `Cx` whose stack lift is dead, after a
  path-safe direct conditional/counting-loop fallthrough X2 sync, after a
  stack-preserving direct/proved-indirect return helper whose `В/О` syncs the
  helper's returned X even when the helper computed a new X, or after a
  transparent direct/proved-indirect return-helper call is also removed when
  only stack/X2-preserving local gap cells stand between them and the lift's
  deeper stack cell is dead: the earlier operation has already supplied the
  hidden X2 sync, and stack-lift producers also supplied the visible X in Y, so
  the extra lift is only a redundant scheduler cell. Jump edges that can enter
  the scanned range without the fallthrough sync keep the lift. The post-producer scan can
  cross a path-safe direct conditional, counted-loop, or proved-indirect
  conditional fallthrough whose opcode has a known fallthrough X2 effect and preserves the
  stack; unknown indirect conditionals remain barriers. It can also cross a
  direct or proved-indirect `ПП` helper chain that reaches `В/О`
  through commands preserving X, stack, and X2; helpers that compute a new X,
  consume stack, restore/overwrite X2, branch, recurse, or expose another entry remain
  barriers. Transparent-helper proofs are memoized per IR body so the forward
  and backward scheduler scans do not re-walk the same helper tree. A separate
  return-sync scan can use stack-preserving helpers that change X, but it still
  refuses helper bodies with stack mutation or context-sensitive X2 restores
  before `В/О`. Targeted entry labels, display/X2 restore context, stack consumers,
  and other flow commands keep the post-producer scan conservative.
- `known-zero-reuse` — reuses a known zero source instead of reloading.
- `inequality-zero-false-branch` — feeds `known-zero-reuse` after a false
  `!= 0` branch, avoiding a fresh zero literal or `Cx`.
- `zero-reuse` — similarly reuses zero in multiple places when liveness is confirmed.
- `stack-current-x-scheduling` — reorders current-X operations to avoid extra
  push/pop-like steps. `stack-carried-read` is the read-side form: a `read()`
  result may stay only in `X` for the immediately following expression, update,
  branch, or display consumer when the rest of the block does not read that
  source name before it is overwritten; the same proof applies after a fused
  `pause; read` stop only as register-pressure relief, because a following
  digit often needs a `В↑` separator when the ordinary store is removed.
  `stack-carried-update` is the state
  update form: ordinary scalar `+=`/`-=` results may stay in `X` for an
  immediately following proved non-branch consumer when the updated state is not
  read later before being rewritten. Unit `+= 1` / `-= 1` updates participate in
  the same proof; when a compact `К П->X` indirect inc/dec is already legal, the
  scheduler keeps that mutation form and carries its returned `X` into the
  consumer instead of expanding it to arithmetic. Branch consumers stay on
  dedicated guard/layout lowerings until they can be measured as post-layout
  candidates.
  Single-use stack temps are kept only when the value is not read before a later
  write on the remaining local path; visible state values (`pause`, `halt`,
  `return`) keep their store if they are read elsewhere. When a shared
  expression helper is already profitable, it wins over the local stack-temp
  rewrite so repeated tails remain shareable. Scalar `+=`/`-=` consumers can
  also use a carried current-X temp when the update delta is the temp itself or
  a unary current-X derivation such as `frac(tmp)`, while collection-specific
  update lowerings keep their own stricter paths. Explicit `sum(...)`
  consumers use the same scheduler when exactly one argument depends on the
  carried value and the other arguments are simple stack loads, so variadic
  accumulator syntax does not force a temporary store. Repeated arithmetic
  consumers such as `tmp / tmp`, including the equivalent `sum(tmp, tmp)` form,
  may duplicate the current `X` through the stack (`В↑`) or use `F x^2` for
  `tmp * tmp`, avoiding both the temp store and the temp recall while still
  preserving the hardware `X1`/hidden-X2 side-effect model. Branch consumers can test
  the carried value directly for conservative compare shapes, but they yield to
  cheaper single-use guard substitution and dedicated domain-error guard fusions.
- `bit-mask-decade-scale` / `bit-mask-decade-index-preload` — chooses the
  cheaper fractional-nibble bit-mask placement form. `10^int(q) * 10` wins when
  `10` is already preloaded by spatial coordinate code; `10^(int(q) + 1)` wins
  when a stack-preloaded `1` is available; with direct digit entry the forms are
  the same length.
- `spatial-sum-hit-stack-restore` — in shared `line_count`/`neighbor_count`
  sum loops, calls the bit-mask hit test while the computed index is still in
  X, advances the offset afterward, and uses `X↔Y` to recover the 0/1 hit
  count from the stack before accumulating. This removes the scratch
  store/recall pair formerly needed to survive offset advancement.
- `membership-collection-x2-restore` — for a packed membership test followed
  by setting the same assignable collection, including an indexed bank cell with
  a prepared indirect selector, uses X2 as the hidden temporary: the mask
  remains in Y, the collection recall synchronizes X2, `К∧; К{x}` performs the
  test, and `.` restores the collection on the jumped set branch before `К∨`.
  Deterministic known-fractional masks skip the redundant `К{x}` and get a
  preserving `К НОП` before `.` to keep the X2 restore gap safe.
- `x2-hidden-temp` — uses X2 as a temporary across X2-preserving logic so the
  active mask can stay in Y and the collection is restored on the target branch
  without adding a dedicated scratch register. Direct conditional opcodes expose
  a path-sensitive X2 profile to these proofs: fallthrough syncs X2, while the
  jump edge preserves the previous hidden value. When X itself is proved to
  equal a register on the sync edge, the X2 proof records the same register.
  Register and value/shape edge projections now share helper semantics, so
  local passes such as branch-target rewrites consume the same direct
  conditional, counted-loop, and proved-indirect selector rules as global X2
  dataflow.
  Indirect conditionals are also path-sensitive for control flow, but both
  edges preserve the previous X2 value; they do not create an X-to-X2 sync. The
  stricter value proof also remembers concrete decimal facts stored by direct
  `X->П r`, reads decimal preload facts from `П->X r` metadata, and rehydrates
  remembered facts on a later direct or proved indirect `П->X r`, while unknown
  indirect stores clear that register value-memory. Hex-like and super preload
  facts are tracked only as structural shapes until a separate proof makes them
  safe to restore. Those structural facts can still feed `ВП`-entry splice
  proofs after direct/proved recalls or the fallthrough side of a direct
  conditional X2 sync. Branch-target `ВП` detection skips labels and orphan
  address-byte cells before the target opcode, so the same
  splice source is available when layout leaves an address gap at the entry.
  The same structural shape equality can prove that a
  redundant recall would not change hidden X2 before a later
  context-sensitive restore after an X2-preserving gap; it still does not make
  hex/super shapes dot-safe. The jump edge remains conservative and preserves
  the old hidden state instead of creating a new shape source.
- `x2-hidden-temp-restore` — turns a direct scratch `П->X r`, or a
  stable-indirect proved scratch `К П->X R7..Re`, into `.` when X2 already
  contains `r`, and either a `.` restore-gap dataflow has seen two safe
  X2-preserving executable steps after the last X2 sync or CFG proves the
  recall starts immediately after an X2 sync, or the shared X2 shape model
  proves a closed-context `/-/` dot source through only free-standing
  `КНОП`/`К1`/`К2` empty ops. The normal stack-lift/context
  guards still prove that the recall's stack shift and previous-command class
  are dead. The proof can come from either X2-register dataflow or the stricter
  X2 value dataflow, so a prior closed-context `.` restore keeps the hidden
  `reg:r` fact available for later scratch aliases. It may also come from
  register value-memory when the scratch register and hidden X2 share the same
  proved decimal fact, even without a live `reg:r` alias. Structural hex/super
  shape-memory remains available to recall-elimination proofs, including
  closed `hex-exponent:*:*` / `super-exponent:*:*` restore-shape facts, but is
  not used as a hidden-temp `.` restore source until a separate dot-safety
  proof exists, except for the VP-only escape where the inserted `.` is the
  first restore feeding an immediately proved same-source `ВП`. Closed
  structural exponent facts prove recall-visible equality; structural mantissa
  facts, including restored exponent shapes, can seed that `ВП` source. If register-memory has
  become too conservative at a join, the pass can still use the dead scratch
  store's own stable source fact (`decimal:*:normalized` or `expr:*`) as the
  hidden-temp proof.
  The scratch-store search may cross a direct conditional or counted-loop
  fallthrough when the path-sensitive X2 dataflow proves that fallthrough edge
  already synchronized the same value into X2; the non-fallthrough edge remains
  governed by ordinary liveness/DSE and does not create an X2 sync proof.
  Counted-loop crossings are refused when the scratch register is the loop
  counter being decremented. It may also cross direct/proved-indirect `ПП`
  helper chains when every nested callee reaches `В/О` without touching the
  scratch register; unknown indirect memory access, recursive helper cycles, or
  another entry label keeps the call as a barrier.
  This exposes the scratch
  register store to ordinary DSE instead of
  requiring a membership-specific lowering; repeated reads of loop/state
  registers are left unchanged because `.` and `П->X r` are both one cell and a
  no-net rewrite can perturb layout.
- `x2-conditional-flag-restore` — extends the hidden-temp rewrite to a scratch
  flag written on mutually exclusive predecessors and recalled after their CFG
  merge. A direct conditional synchronizes visible X into X2 on fallthrough but
  preserves the previous X2 on its jump edge. The rewrite is therefore admitted
  only when relational dataflow proves `X2 == scratch` on every incoming path,
  every reaching store sees the same normalized dot-safe decimal in X and X2,
  and no path can read or overwrite the scratch before the merge. The final
  `П->X scratch` becomes `.`, after which ordinary DSE removes all reaching
  stores. The emulator-pinned two-branch fixture changes
  `61 5E 06 42 51 07 42 20 62 50` into
  `61 5E 05 51 05 20 0A 50`: two program cells and the scratch register are
  saved for both zero and nonzero inputs.
- `x2-dead-restore-before-overwrite` — removes a proved-safe X2 restore whose
  visible `X` result is immediately overwritten by a hard X/X2 replacement
  command. Consecutive same-segment restores and free-standing separators are
  removed as one run, while labels split the removable run. The overwrite
  search may cross direct/proved-indirect `ПП` helper chains that reach `В/О`
  through only nested transparent helper calls and restore-transparent
  empty/address cells; helpers that restore X2, store X, consume stack, branch,
  recurse, or expose another entry remain barriers.
  The proof uses
  decimal X2 value facts for `.`/`/-/` and mantissa/exponent-entry state for
  `ВП`; structural hex/super `ВП` sources are accepted only as shape facts,
  while unknown register-valued X2 facts are kept because hex/non-normal
  preloads can make the restore itself observable.
- `x2-register-dataflow` — tracks definite states of the form “X2 currently
  equals register `r`” through X2-preserving code, stores, known indirect memory
  recalls, direct or proved-indirect calls into the graph, proved indirect flow
  targets (`indirect-target=NN`), and branch-specific direct conditional
  effects. Stable indirect-flow selectors preserve register-valued X/X2 facts;
  mutating selectors drop only facts about the selector register that the
  hardware address computation changes. The same proof now tracks a narrow
  register-valued `Y` fact through stack shifts, `X↔Y`, `Y->X`, Y-keeping
  operations, and non-staling register writes, so `Y->X` followed by an X2 sync
  can recover the register alias without falling back to the heavier value
  lattice. Direct `В/О` continuations sync X2 from
  the returned X value when that value is proved; if returned X is unknown, the
  proof is cleared. Stops, opaque X2-affecting ops, and unknown indirect flow
  also clear the proof. Recall-removal passes use it to remove redundant
  `П->X r` re-syncs
  while still preserving immediate `.`/`/-/`/`ВП` context. When X and X2 are proved to
  share a register value, `X->П s` extends the proof with `s` as another alias
  for that hidden value; overwriting `s` from a value no longer equal to X2
  removes the alias. A separate CFG fact tracks points reached immediately
  after an X2 sync on every incoming path, including direct `В/О` call
  continuations, so restore passes do not have to rely on a purely linear
  previous-op scan. Opaque X/X2 equality produced by a known instruction is
  carried as an `expr:<step>` token; closed-context `/-/` creates a fresh
  expression token rather than collapsing the value to undifferentiated
  `same:unknown`, and also creates a stable `expr-key:0B(<source>)` when the
  closed-context source is already a proved register, normalized decimal, or
  stable expression key. For shared structural exponent sources, the sign
  source key is canonicalized through the proved restored mantissa when that
  closed form is also shared, so `hex-exponent:FACE:3` records
  `shape:hex:FACE000:mantissa` rather than a duplicate raw-exponent key. An
  opaque producer-local `expr:<step>` can itself be the source of a later
  unary, binary, or closed-context stable expression key, so repeated pure operations
  over the same hidden computed source are compared as
  `expr-key:<opcode>(expr:<step>)` instead of unrelated fresh opaque producers.
  Whitelisted documented pure computations such as
  `F sqrt`, `F x^2`, `К [x]`, `К {x}`, arithmetic `+`/`-`/`*`/`/`, `F x^y`,
  `К max`, and `К ∧`/`К ∨`/`К ⊕` also seed an opaque `expr:<step>` value in
  visible X while leaving X2 untouched; a later explicit X2 sync (`В↑`, F*
  empty, direct conditional fallthrough, etc.) can then carry that exact
  computed value as a hidden temporary. Producer-local `expr:<step>` facts do
  not survive CFG backedges, context-mixed `ПП`/`В/О` call-return edges, or
  register-memory carried across them; only operand-shaped `expr-key:*` facts
  are allowed to prove equality through a repeated entry. Documented unary
  X-only computations
  additionally seed a stable `expr-key:<opcode>(<source>)` fact when the source
  is a proved register, normalized decimal, raw decimal value fact normalized by
  restored-visible value, or earlier stable expression key. The same
  restored-visible normalization feeds concrete pure unary/binary decimal
  results, and value+shape restored-visible decimal proofs use one combined set
  helper so raw decimal facts and exact decimal display-shapes are compared by
  the same normalized visible value. The stable-key concrete gate delegates to
  that shared evaluator, so
  decimal, exact display-shape, and structural-unary concrete proofs cannot
  drift into separate opcode-specific suppression rules; it still does not make
  the raw mantissa shape dot-safe and does not promote it to a `ВП`
  display-shape proof.
  Closed-context `/-/` states that produce a decimal mantissa also record that
  mantissa as an explicit `ВП` sign source. Exact decimal display-shapes and
  structural hex/super sources have a separate explicit sign-shape channel,
  distinct from ordinary `vpEntryShape`; path-sensitive preserving branch edges
  can carry these sign sources onward for a later `/-/ ВП` without promoting the
  same edge into an ordinary `ВП` entry source.
  The documented `F pi` stack producer seeds the stable `expr-key:20()`,
  the hardware decimal constant `3.1415926`, and its display shape
  `mantissa:3.1415926:decimal`. Emulator-verified exact
  special values for documented functions are also modeled: `F e^x` on `0`,
  `F lg`/`F ln` on `1`, inverse/direct sine and tangent on `0`, inverse cosine
  on `1`, direct cosine on `0`, and `F x^y` exact cases (`0^y`, `1^y`, `x^1`,
  and positive `x^0`). For concrete normalized decimal `X`, `F x^2`, finite `F 1/x`,
  perfect-square `F sqrt`, integer-exponent `F 10^x`, `К |x|`, `К ЗН`, and
  `К [x]` seed exact decimal results in visible X while preserving the old X2
  fact. If that exact result has a provable display form within the mantissa
  width, the shape layer records it as either dot-safe `mantissa:*:decimal`
  or structural scientific `exponent:*:*:decimal`; fractional and wide/small
  exact decimals therefore keep their calculator display shape without being
  flattened into ordinary mantissas. Exact decimal-only structural displays use
  this same unary computation path: a source such as `hex:-0.123:mantissa`
  through `F x^2` can produce a normalized decimal value and scientific display
  shape, and a later real X2 sync can materialize that value from a stable
  `expr-key:*`. Raw leading-zero structural spellings remain shape-only, and
  the original structural source is not promoted to dot-safety. Exact decimal display-shape equality is a
  visible-`X` proof only: closed forms such as `exponent:1:8:decimal` can match
  the same stored display shape, but they are not made dot-safe for `.` restore
  rewrites. These canonical decimal display shapes can also seed opaque
  stable-expression source keys; shape-only decimal display shapes, including
  exact exponent display forms, do this only when an equivalent
  `decimal:*:normalized` value fact is not already present or when the
  operation cannot prove an exact decimal result. When a
  unary operation does prove an exact result from the restored-visible decimal
  display, the result is recorded as a normal decimal value while the original
  display-shape source still is not treated as a dot-safe X2 alias. Stable
  expression keys for structural exponent-entry sources prefer the proved
  restored mantissa when closure is available (`hex:Г; ВП 2` keys as
  `shape:hex:Г00:mantissa`); the raw `hex-exponent:*:*`/`super-exponent:*:*`
  source key remains only as a fallback when no closed structural mantissa can
  be proved. The same canonical structural source-key set is used by
  `ВП`/source equality and closed sign-source proofs, so the comparison does
  not carry both the raw exponent-entry spelling and its restored mantissa.
  Stable `expr-key:*` facts canonicalize structural `shape:*` operands
  recursively as well, so a hidden-temp proof that already contains
  `shape:hex-exponent:Г:2` is reused as `shape:hex:Г00:mantissa` instead of
  becoming a separate computed value. Exact decimal display-shape operands,
  including decimal scientific `exponent:*:*:decimal` forms and exact ordinary
  mantissas, canonicalize to `decimal:*:normalized` source keys; this avoids
  splitting stable keys by display spelling without making the original shape
  dot-safe. If an `expr-key:*` contains a `shape:*`
  operand that the shape algebra cannot prove, the key is discarded instead of
  being kept as an opaque stable proof. The reverse `shape:*` source-key decode
  uses the same restored-display algebra, so exact decimal exponent displays
  and closed hex/super exponent entries feed concrete-result checks through the
  same canonical shape facts that originally created the key. X2 value-set
  operations, register-memory storage/recall, and CFG joins keep the same canonical form, so equivalent
  stable-expression facts do not split after path-sensitive propagation.
  Stable sign-change keys over structural operands also materialize signed
  structural shape facts when a later X2 sync rebuilds the shape set
  (`expr-key:0B(shape:hex:012:mantissa)` seeds
  `hex:-012:mantissa`), while raw/non-normal structural spellings still do not
  become decimal value facts. Non-decimal trailing-zero mantissas that may be
  restored structural exponent sources remain on the explicit exponent-context
  path instead of being materialized as ordinary mantissas.
  VP source joins also use source keys: a raw decimal mantissa path and an exact
  decimal display-shape path can keep their shared mantissa/sign source without
  normalizing leading-zero text, while structural exponent/mantissa spellings
  meet at the restored mantissa source. These joins accumulate every proved
  common source class instead of stopping at a direct raw/shape intersection, so
  a CFG merge can preserve both a shared ordinary mantissa and a separate shared
  exact display/structural source. Store-side and proved indirect-flow `ВП`
  splice proofs now use the same mantissa splice model result shape
  (`decimal` plus `structural`) as first-digit splice, so decimal mantissa
  values and hex/super structural shapes are derived by one model operation
  instead of parallel string-specific walkers. The consumer side also has a
  unified `ВП` source model view (`mantissas`, `shapes`, and canonical source
  keys), so equality, sign-source, recall-preservation, and join proofs consume
  the same source-key algebra instead of rebuilding decimal and structural keys
  independently. Restore-gap source analysis carries those source models for the
  pre-run, proved-`ВП`, and sign-source sides alongside the boolean rewrite
  decision, so later planner candidates can inspect the exact shared source
  evidence instead of re-deriving it from state fields. The `proved-vp`
  transition now delegates to the same source-match analysis and records the
  match class (`same-exponent-context`, ordinary source, non-zero sign source,
  explicit sign source, or mismatch), making source-preservation decisions
  inspectable by later candidate scoring instead of opaque booleans. The
  restore-gap planner carries that exact match class into `vp-splice`
  candidates; when two removable ranges are otherwise equal, the pass prefers
  the stronger source proof, including the named sign-restore source proof
  when both candidates expose one, before falling back to legacy stage order.
  Closed `/-/` shared-source proofs use the same canonical value sets before
  comparing visible `X` and hidden X2, so sign-change keys remain reusable
  after mixed raw/canonical paths meet.
  Hex and super displays are not promoted to decimal shapes without
  a separate display proof. For concrete decimal `X`, `К {x}` also
  seeds the exact normalized fractional decimal value in visible X while
  preserving the old X2 fact; its display shape is kept as a separate
  exponent-entry fact for non-zero fractions (`0.2` as
  `exponent:2:-1:decimal`, `0.0012` as `exponent:1.2:-3:decimal`) so later
  `ВП`/`.` context sees the same scientific display shape as the calculator;
  negative integers produce visible decimal zero and still seed an `errorProne`
  `mantissa:-0:decimal` shape so later X2 analysis can remember the signed-zero
  display context without treating hidden X2 as ordinary zero. Once a
  later X2 sync proves that same signed-zero shape in both visible `X` and
  hidden X2, it can seed a `-0` `ВП` mantissa source while still remaining
  error-prone for dot-safety.
  Concrete normalized decimal `Y,X` operands for `+`, `-`, and `*` also seed
  exact decimal results when the normalized result stays within the dataflow's
  eight-significant-digit bound; `/` does the same only when the reduced
  quotient has a finite decimal expansion. Short ordinary integer results from
  exact decimal binary operations also seed the same display-shape proof:
  ordinary results use dot-safe `mantissa:*:decimal`, while fractional and
  wide/small scientific results use `exponent:*:*:decimal`. The binary
  computation path also accepts exact decimal-only structural display operands:
  closed structural exponents such as `hex-exponent:-1.23:-1` can be used as
  visible `-0.123` for `+`, `-`, `*`, and finite `/` proofs, without promoting
  raw leading-zero structural mantissas or making the structural source
  dot-safe. `К max`
  is modeled for concrete normalized decimal operands with the MK-61 zero quirk
  preserved: if either operand is exactly zero, the proved result is zero.
  `К ∧`, `К ∨`, `К ⊕`, and `К ИНВ` share the MK-61 mantissa-nibble model used
  by constant folding and seed decimal facts only when every resulting nibble is
  still decimal, including results computed from structural hex/super display
  operands. The raw result display remains tracked as shape-only metadata, so
  non-normal hex-shaped displays are not treated as freshly entered decimal
  mantissas; when the structural bitwise result is decimal-only, the proof also
  records the exact decimal display shape alongside the structural spelling.
  Stable expression keys use the same structural-unary concrete proof for
  `x^2`, `К ЗН`, and `К ИНВ`, so a decimal-only structural result is
  represented by the concrete decimal fact instead of also keeping a redundant
  opaque `expr-key:...(shape:...)`. The `x^2` proof includes only the
  emulator-pinned `super` case `FA..FF -> 0`; general `super` normalization is
  still deferred and remains shape-only.
  A-F/hex-cell results seed shape-only structural `hex:*` mantissas
  when both operands can be parsed as Latin hex nibbles or known
  MK-61 display glyphs `С`/`Г`/`Е`, while unknown glyph cells remain
  conservative. The shape parser and preload recognizer use that same closed
  digit set, so arbitrary Cyrillic display letters such as `Ж` no longer enter
  the structural X2 lattice as if they were proved hex digits. They also reject
  malformed mantissa spellings with multiple decimal points, while preserving
  MK-61 display separator cells such as the embedded `-` in `8.70Е2-6С`.
  `К °->′`,
  `К °->′"`, `К °<-′"`, and `К °<-′` seed exact decimal facts only when the
  domain is safe, the rational sexagesimal conversion has a finite decimal
  expansion, and the normalized result fits the eight-significant-digit
  machine-mantissa proof bound. Integer trailing zeroes may be carried as an
  exact scientific exponent shift without creating an ordinary mantissa display
  shape. The structural hex exponent arithmetic also recognizes the strict
  closed single-nibble forms produced by the same shape algebra (`Г`, `Г00`,
  `.Г`, `0.Г`, `0.0Г`) as exponent operands, and the square proof recognizes
  fractional single-nibble exponent-entry forms by subtracting the fractional
  width from the effective exponent (`0.BE2` behaves like `B0`). The pinned
  zero-square `A`/`Е`/`F` fractional forms share the same exponent shift. Only
  the already pinned table cases are folded. Structural hex `+`, `-`, `*`, and `/`
  first lower each proved shape source through one arithmetic operand model:
  exact single hex digits, the strict closed/exponent single-nibble forms, and
  direct carry-normalized integer displays become `digit`, `exponent`, or
  `carry-normalized` operands. A carry-normalized operand is then treated as an
  exact decimal operand for proved `+`, `-`, `*`, and finite `/` arithmetic,
  still requiring the original direct display-shape proof before it can enter
  the arithmetic model. `super:*`, ambiguous fractional tails, and
  unsupported/non-direct carry shapes stay structural-only. The opcode tables then
  enumerate one product fact for each proved operand pair and derive both the
  normalized decimal value and display-shape facts from that same product, so
  value and shape proofs cannot drift between opcode-specific local tables. Bitwise
  operators remain on the separate mantissa-nibble model because their raw
  hex/super display result is not necessarily decimal. Decimal-only structural
  mantissa shapes also carry a normalized decimal in the shape model, but they
  become visible value facts only when the structural spelling is already the
  exact decimal display (`hex:123:mantissa`, or a closed structural exponent
  such as `hex-exponent:123:1` -> `hex:1230:mantissa`, or an exact fractional
  display such as `hex:-0.123:mantissa`). Leading-zero, trailing-zero raw
  structural spellings, and non-decimal hex/super cells stay shape-only and
  still are not dot-safe X2 restore aliases. Stable expression keys canonicalize
  only those exact structural decimal display sources to
  `decimal:*:normalized`; ordinary decimal display shapes, especially exact
  exponent displays, stay shape-keyed so VP/sign-source context is not
  collapsed into plain value equality. Reverse decimal/hex division also uses
  its own emulator-pinned table for decimal `0..9`/`18` in `Y` and structural
  `A`..`E` in `X`, preserving non-normal display shapes such as
  `exponent:0.4444443:-1:decimal` separately from normalized decimal value
  facts. Signed, multi-nibble, trailing-tail, and
  unsupported-exponent forms remain structural. Wider products/quotients, division by zero,
  non-terminating division, irrational square roots, fractional powers of ten,
  remaining non-zero powers, hardware-rounded sexagesimal conversions, and
  non-decimal cases remain structural/opaque rather than pretending to be an
  ordinary decimal value.
  Later passes can therefore distinguish visible no-op
  integer/fraction/sign transforms and exact arithmetic transforms from
  observable hidden-X2 restores.
  Register-sourced keys are version-sensitive: a later direct/known-indirect
  store to that register, counted-loop mutation, or mutating indirect-flow
  selector edge drops `expr-key:*reg:r*` facts from the value lattice and
  register-memory, unless the store is proved to write the same `reg:r` value
  back.
  That lets repeated `F sqrt(2)`-style computations and their closed sign
  changes meet in X2 dataflow without relying on the producer address. The
  value dataflow also tracks a value-only `Y` fact through proved stack shifts,
  through `X↔Y` swaps, through undocumented `Y->X` copies that leave hidden X2
  untouched, and through documented operations whose stack profile keeps `Y`, so
  stack-consuming documented pure computations seed
  `expr-key:<opcode>(<Y>,<X>)` when both operands are stable sources, using a
  producer-local `expr:<step>` operand only when that operand has no more stable
  register/decimal/shape/key name, and no
  concrete decimal result has already been proved; otherwise they remain
  producer-local. Stable keys for commutative binary opcodes (`+`, `*`, `К max`,
  `К∧`, `К∨`, `К⊕`) canonicalize operand order, while
  non-commutative opcodes keep the hardware `Y,X` order. Structural arithmetic
  keeps operand order when MK-61 display-shape rules can distinguish the two
  sides; structural bitwise `К∧`/`К∨`/`К⊕` still canonicalizes because the
  shared mantissa-nibble model is commutative. Display-role, barrier,
  exposing, undocumented, dangerous, and random-like commands do not seed such
  facts. The same stack transfer model carries structural `Y` shape facts for
  hex/super values through `В↑`, `X↔Y`, and documented Y-keeping operations, so
  a later store/recall can still use shape-memory proofs without decimalizing
  those values. X-preserving stack transfers use the effective visible-X shape
  view, so stable `expr-key:*` display/structural shapes are materialized into
  the explicit `X`/`Y`/synced-X2 shape sets when `В↑` copies and syncs them.
  For `Y->X` and `X↔Y`, an immediately following `ВП` still uses the old
  X2/visible-`X` transient source, matching the hardware restore context. Once
  an empty op closes that transient context, the next `ВП` source bookkeeping
  uses the copied or exchanged `Y` value and shape as the new visible `X`, while
  hidden X2 remains the old tail; this keeps decimal and structural first-digit
  splice proofs aligned with both immediate and delayed stack-copy contexts.
- `stack-resident-temps` — keeps up to four consecutive single-use temps on the stack, using `В↑` lifts and restore sequences (`X↔Y` / `F reverse`) before direct stack-based consumers. The stack expression lowerer handles `sum(...)` as the same addition tree, can duplicate one repeated stack-resident operand through `В↑` or `F x^2`, and applies one-argument calculator transforms such as `frac(a)` directly after restoring the temp instead of recalling it from memory.
- `stack-resident-indexed-temp` — keeps a single-use temp in X across one indexed compound store `cells[i] op= temp` when the temp is consumed exactly once and selector/index setup is not temp-dependent.
- `stack-resident-control-flow` — marks stack-temp fusion that crosses stack-preserving `if` / `while` / `dispatch` regions; these regions cannot clobber live temps and the lowering rebuilds stack state if the region requires it. `branch-y-payload-forwarding` handles the complementary two-definition diamond: after computing a single-use payload, its zero-tested guard is placed in `X` while the payload remains in `Y`, where either branch consumes it directly instead of storing and recalling it twice. A locally stack-preserving expression can supply this arrangement directly; a proved one-result stack-entry call may additionally carry the preceding producer through its ABI via `interprocedural-y-value-forwarding`. The proof is source-name-independent, requires one commutative scalar update on each branch, and rejects later payload reads, guard access by the intervening producer, and any program with raw stack access.
  Candidate discovery and lowering follow the reaching definitions of the zero-tested guard and common operand. The constant evaluator checks either side of the comparison. Independent scalar statements may be delayed past the diamond only when their physical reads and writes commute with each crossed producer and both updates. This includes global accesses of straight-line scalar callees; unknown effects, indirect accesses and interaction anchors block motion.
- `dead-temp-store` — removes temporary stores after their last read when no longer needed.
- `store-recall-peephole` — collapses direct or stable-indirect proved
  same-cell `store` then immediate `recall` pairs, and adjacent recalls to
  another cell when value/shape dataflow proves the recalled decimal value or
  structural display shape is already in X. Structural display equality uses
  the shared exponent-shift shape algebra, so a recalled `hex:Г00` can match
  an X value built as `hex:Г; ВП 2` without making either side decimal. The
  rewrite is refused when the
  recall supplies the last X2 sync before `.`/`/-/`/`ВП` before the next X2-affecting op, including
  direct `В/О` returns, or lifts the stack for a downstream consumer through
  direct or proved-indirect flow. If X2-register/value/shape dataflow proves
  that X2 already contains the same register, decimal fact, or structural
  hex/super display shape and a preserving command remains before the restore,
  the recall is no longer considered the required sync. The same shared guard
  also permits a direct or proved stable-indirect decimal/structural recall
  immediately before `ВП` when the active decimal mantissa or structural `ВП`
  source already matches the recalled source; recalls before a free-standing
  `/-/ ... ВП` gap are handled the same way when the store-backed decimal sign
  source, a proved closed `X == X2` normalized-decimal sign source, or a proved
  shared structural hex/super source shape already matches the recalled source,
  including through transparent direct/proved-indirect return helpers. A store or other
  context-closing command keeps the recall as the visible source. Mutating
  `R0..R6` indirect
  selectors are kept because their selector side effects are observable.
- `dead-store-elimination` — full pass removing pointless direct stores and
  stable-indirect `К X->П R7..Re` stores with proved memory targets, while
  keeping stores that are observable through number-entry, proved indirect-flow
  liveness, mutating `R0..R6` indirect selector side effects, or the `ВП`/X2
  restore context. A separate first-pass `exact-stack-dead-store-elimination`
  candidate removes joined-return false positives only while every flow target
  remains symbolic; it never shifts an already materialized numeric selector.
- `repeated-assignment-value-reuse` — reuses the same computed value across multiple assignments, but yields to `initialized-counted-while-loop` when one of the repeated stores is the initializer for a following countdown loop. A one-cell literal reuse must not hide the much shorter `F Lx` loop shape.
- `repeated-assignment-counted-loop-reuse` — bridges that conflict: prefix
  assignments sharing the counted-loop initializer literal are stored from the
  same current X, and the loop still lowers through the normal `F Lx` counted
  tail.
- `int-frac-shared-tail` — a shared int/frac return tail reduces duplication.
- `divmod-pair-fusion` — fuses a sum of two or more `int(value / divisor)` terms
  with the immediately following, same-order assignments of
  `value - int(value / divisor) * divisor`. Each numeric nonzero divisor is
  evaluated once per quotient/remainder pair; the quotient is preserved on the
  MK-61 stack while the remainder is stored. The matcher rejects aliases,
  repeated source registers, reordered or mismatched remainder stores, and
  nonnumeric divisors.
- `single-use-producer-forwarding` — uses the common stack-residency def-use
  analysis to discover scalar assignments or arithmetic updates and their first
  safe reads without being told what the consumer is. It derives each complete
  value expression, rejects changed dependencies, control/interaction barriers,
  impure calls, and cross-producer dependencies, then records the definitions in
  the ordinary lowering context. The first `emit_recall` computes the pending
  definition and records a legal store insertion point while consuming current
  `X` directly. A second emitted recall backpatches the store at that point; a
  destructive overwrite first discards it. Stack-only or unsynchronised current-X
  dependencies fail closed. Consequently arithmetic, helper, and fused consumers
  all use the same mechanism; `divmod-pair-fusion` has no forwarding parameter or
  adapter.
- `packed-digit-permutation-fusion` — replaces a complete width-3..8 decimal
  reversal assembled from `digit_at()` terms with one `F L0..L3` extraction
  loop. For width `w`, the accumulator and fractional tail fit together when
  `2*w - 1 <= 8`. The loop then truncates the source, adds the scaled tail
  to the accumulator, and shifts both with a single multiplication. Wider
  reversals truncate each digit before addition to prevent a rounded carry.
  A dedicated logical counter is fixed to the required register class and
  remains subject to normal liveness/interference proofs; incomplete,
  duplicated, mixed-source, or nonconstant mappings retain ordinary lowering.
- `subroutine-part-shared-tail` — computes one shared pure operand once and
  derives both `К [x]` and `К {x}` through one stack-tail, matching the same
  reduced-unary-return pattern used by `int-frac-shared-tail`.
- `z-stack-derived-tail` — shares a single operand once and uses one stack-tail (`X↔Y`, `X↔Z`, then restore) to derive adjacent `К [x]`/`К {x}`-style results, avoiding duplicated unary math work.
- `z-stack-derived-value-reuse` — lowers Z-stack pressure by moving values through warm locations.

## 13) IR pass pipeline (fixed-point)

The IR pipeline defined in `native/src/core/passes/index.cpp` runs repeatedly:

When enabled by candidate search, `exact-stack-dead-store-elimination` is the
first phase in each iteration. It can change geometry only while all direct
flow remains symbolic and no indirect or orphan address form exists; this
ensures the first successful erasure precedes every address-sensitive pass,
while later fixed-point iterations fail closed after targets are materialized.

1. `redundant-prologue-elimination` — removes duplicate `display+HALT` prologues immediately before a jump target when an identical prologue is already at that jump target.
2. `tail-call-lowering` rewrites framed tail calls and common explicit continuations into direct tail flow. It does not equate `ПП proc; БП 00` with an empty-stack return: ROM continues at physical 01, not 00. The separately proved final-layout `БП 01` optimization remains available.
3. `tail-branch-inversion` — flips `cjump` condition when the then-path is only a single tail jump and the target label is uniquely referenced.
4. `conditional-branch-trampoline` — when enabled by a layout candidate, retargets a conditional branch to a later identical conditional with the same final destination. The taken path reaches the same target after re-testing the unchanged X value, but layout now has a legal middle-entry address for fractional/preloaded selector packing.
5. `shared-call-tail` — groups repeated `call` + `jump` tails (three or more occurrences), emits one shared helper tail, and replaces duplicates with `БП` to that helper.
6. `return-suffix-gadget` — finds repeated return-ending blocks ending in `return`, extracts one shared suffix, and redirects additional copies to it.
7. `shared-terminal-tail` — finds repeated straight-line suffixes that already end in unconditional flow (`БП`, `К БП r`, or `В/О`) and replaces extra copies with a jump into the canonical suffix; it refuses programs with absolute numeric flow targets.
8. `return-zero-jump` — when no procedure calls are used, replaces a backward jump to `01` with `В/О` and tags it as an empty-stack optimization. It is followed by `return-trampoline`, which reuses an already-present `В/О` in physical cell `00` and rewrites direct `БП`/`F x?0` branches targeting that cell into one-cell `К БП r`/`К x?0 r` flow through a compiler-owned stable selector; it refuses the rewrite when a later absolute numeric target could be shifted.
9. `store-recall-peephole` — removes `X->П r` immediately followed by `П->X r`, stable-indirect proved same-cell `К X->П R7..Re` followed by `К П->X R7..Re`, or an adjacent recall to another cell when the shared value/shape proof shows the recalled decimal value or structural hex/super display shape is already visible in X, including exact decimal display-shape versus ordinary decimal-value equality after restored-visible normalization and non-negative structural exponent shifts such as `hex:Г; ВП 2` matching `hex:Г00`. Shape proofs use the same effective value/shape view as X2 state predicates, so stable `expr-key:*` computations carrying structural or decimal display shapes can prove visible-X equality and hidden-X2 sync equality without a separately materialized shape set. The rewrite fires only when the recall is not the last X2 sync before a context-sensitive `.`/`/-/`/`ВП` restoration before the next X2-affecting op, including direct conditional/`F Lx` fallthrough syncs and direct `В/О` returns, or when the same shared proof shows X2 already carries the recalled decimal value, an exact decimal display-shape's synced normalized value, or structural hex/super shape across an X2-preserving gap. Exact-display normalized-value proofs can come from hidden X2 value facts or hidden dot-safe decimal display-shape facts, but still cover `.` restore exposure only; they are not accepted as general `/-/` or `ВП` previous-command context replacements. Shape/value equality for visible X does not promote raw decimal mantissas or exact display-shape facts into general redundant X2 sync proofs for future `.`/`/-/`; the hidden decimal value or dot-safe display shape must already have been produced by a real X2-sync boundary. A direct or proved stable-indirect decimal/structural recall immediately before `ВП`, including across non-executable address-byte cells, or before an X2-preserving gap and then `ВП`, can also be removed when the active decimal mantissa, exact decimal display-shape source, or structural `ВП` source already matches the recalled source through the shared VP source-key algebra; that display-shape proof is VP-only and is not counted as a general redundant shape sync for `.`/`/-/`. Decimal recalls before a free-standing `/-/ ... ВП` gap are also removable through the shared VP restore-gap/source analysis when the store-backed sign source, proved closed `X == X2` normalized-decimal sign source, exact decimal display-shape sign source, or proved shared structural hex/super source already matches the recalled mantissa/source, including through transparent direct/proved-indirect return helpers. A store or other context-closing command keeps the recall as the visible source. Its stack lift still cannot reach a downstream binary/stack-consuming op through direct or proved-indirect flow unless the shared stack+X2 scheduler proves a previous kept stack-lift+X2 producer already left the same visible value in `Y` and the deeper stack difference is dead; that duplicate-`Y` proof uses the current dataflow equality of visible `X` and `Y`, so the backward scan may cross stack-preserving X-changing commands such as `Cx` and stack-preserving return helpers without requiring the earlier `X` value to survive. Mutating `R0..R6` indirect selectors and loop-counter recalls are not folded when the hardware side effect is observable.
10. `pre-shift-stack-lift` — removes `В↑` before direct/indirect `П->X`, `F pi`, another stack-shifting producer, a linear `В/О` return, or a direct conditional/counted-loop fallthrough X2 sync, possibly through stack-preserving labels/stores/plain ops, path-safe direct conditional/counted-loop/proved-indirect conditional fallthroughs, and stack-preserving direct/proved-indirect return-helper chains, when that following operation already supplies the current X in Y or syncs the same X into X2, unless the call-return-aware CFG stack/X2 exposure proofs show that some skipped or downstream edge can observe the removed lift/sync. Direct/proved-indirect return helpers are also classified as stack-lift + X2-sync producers when their linear body contains exactly one producer (`П->X`, stable indirect recall, or `В↑`), all commands before it preserve stack, and all commands after it preserve stack/X/X2 through `В/О`; the single producer may itself sit in a nested direct or proved-indirect return helper chain. A second producer, stack consumer, X2 restore, display-sensitive cell, recursive helper cycle, or extra entry label keeps the helper opaque. It can also use a following stack-preserving direct/proved-indirect return helper as an X2 sync even when the local gap or the helper computes a new X before `В/О`, provided the scanned gap preserves stack and does not perform a context-sensitive X2 restore, and the callee has no stack mutation or context-sensitive X2 restore before return. The forward and backward X-preserving-X2-sync proofs are shared helper logic, while the forward return-sync proof deliberately uses the looser stack-preserving/no-restore gap because the return overwrites X2 from the helper's returned X. Plain X-preserving syncs, direct/loop fallthrough syncs, proved stable-indirect conditional fallthrough gaps, linear `В/О`, transparent direct/proved-indirect return helpers, and hard X/X2 overwrites use one scheduler model with memoized transparent-helper proofs. It also removes a `В↑` after any proved stack-lift + X2-sync producer (`П->X`, proved stable `К П->X`, another `В↑`, or a direct/proved-indirect helper classified as that single producer), X-preserving X2 sync, hard X/X2 overwrite, or stack-preserving return helper that syncs the helper's returned X across local stack/X2-preserving gap cells, path-safe conditional fallthroughs with known X2 effects, and direct/proved-indirect return-helper chains that preserve X, stack, and X2, when the added stack lift cannot reach a consumer and no targeted entry label, display/X2 restore context, stack consumer, recursive helper cycle, unknown indirect conditional, jump edge entering the scanned range without the fallthrough sync, or other flow command interrupts the producer-to-lift proof.
    The scans for the next stack-shifting producer and previous/following dead hard X2 overwrites are
    shared helper code (`x2NextStackShiftingProducerIndex`,
    `x2NextHardX2OverwriteIndex`, `x2PreviousHardX2OverwriteIndex`,
    `x2NextStackPreservingReturnX2SyncIndex`,
    `x2PreviousStackPreservingReturnX2SyncIndex`,
    `x2KnownReturnCallReachesStackLiftAndX2Sync`), so later stack+X2 scheduler rewrites use
    the same fallthrough, direct-return, and stack-preserving-gap rules instead
    of reimplementing them locally. Recall-removal users consume
    `planRecallRemovalWithStackScheduler`, which combines the base X2/stack
    exposure analysis with the previous duplicate-`Y` producer override; branch
    target reuse supplies its projected branch state and target exposure index
    to the same planner. Replacement-to-dot passes use
    `planX2ReplacementStackLift` for the same producer proof while also carrying
    pass-local invalidated producer indexes, so a literal/hidden-temp rewrite
    cannot rely on a stack-lift producer that the same pass has already
    replaced with `.`. Plain context-sensitive X2 restores
    (`.`, `/-/`, `ВП`) and display-sensitive cells are barriers for those
    scans even when their stack profile is otherwise preserving. When those
    scanners meet direct numeric flow (`БП NN`, `ПП NN`, `F x?0 NN`, or
    `F Lx NN`), they follow only proved backward targets whose addresses cannot
    be shifted by the candidate deletion; forward numeric targets remain opaque.
    Proved indirect flow (`indirect-target=NN`) is followed normally in
    non-deletion scans, but replacement-to-`.` scans apply the same
    address-stability bound so a deleted entry range cannot stale a selector.
11. `jump-to-next-threading` — removes unconditional jumps where target is the next label in sequence.
12. `jump-thread` — threads labels by replacing jumps to label chains with the final target label.
13. `flow-x-reuse` — runs forward CFG data-flow for values already held in X and removes a direct `П->X r` or stable-indirect `К П->X R7..Re` with a proved memory target when every predecessor reaches that point with the same value still in X, including concrete decimal equality proved through X2 register-memory or decimal preload metadata after X was rebuilt; proved indirect flow targets (`indirect-target=NN`) and resolved absolute numeric direct targets are included in the CFG, direct and proved-indirect `ПП`/`В/О` edges carry X facts into callees and back to continuations, documented empty operators `К НОП`/`К 1`/`К 2` preserve X facts, stable selectors preserve the X fact, counted-loop `F L0`..`F L3` backedges preserve visible X for non-counter registers while dropping the decremented counter alias, and mutating selectors drop only the mutated selector register from the proof. Unknown indirect flow and unresolved absolute numeric targets are still refused; when absolute numeric targets exist, a recall deletion is allowed only at or after the latest resolved numeric target entry, so earlier deletions cannot stale an address operand. Recalls that provide the last X2 sync before `.`/`/-/`/`ВП` before the next X2-affecting op, including direct `В/О` returns, or a stack lift that can reach a downstream consumer through direct or proved-indirect flow are kept unless the shared stack+X2 scheduler proves a previous producer that this pass keeps already supplied the same visible value in `Y` and the deeper stack difference is dead.
14. `branch-target-x-reuse` — removes the first direct or stable-indirect proved recall in a unique branch target when the source direct conditional, counted loop, or proved stable-indirect conditional target preserves the same recalled value in X, or when the target-entry X2 register/value/shape proof shows the same register, decimal value, or structural hex/super shape is already visible. Loop-counter recalls and mutating indirect selector recalls are excluded because `F Lx`/`К x?0 R0..R6` mutate those registers. `С/П` counts as a no-fallthrough separator for the uniqueness check. Target uniqueness is resolved by the actual executable entry index, so alias labels or alternate numeric/indirect entries to the same cell keep the recall. The proof may cross free-standing stack/X2-preserving empty prefix cells, direct stores, proved stable-indirect stores, address cells, and transparent direct/proved-indirect return helpers before the target recall, carrying the branch's projected jump-edge X2 register and value/shape state through those cells; a prefix store can itself prove that the later recalled register is already visible in X. Return helpers are accepted only through the shared stack/X/X2-preserving proof, and their body value/shape effects are replayed for the target-prefix projection, so a helper that stores the incoming X can also seed the later recall proof. X2-sensitive checks are run against that projected path state, not only the globally joined target state, so unique branch entries can reuse X2/sign-source facts even when ordinary dataflow also models continuation after `С/П` or cannot follow numeric direct targets. The same numeric-target layout guard as `flow-x-reuse` is used: unresolved absolute targets keep the pass off, and deleting a branch-target recall before a later resolved numeric target is refused. The rewrite is also refused when the target recall is needed as a `.`/`/-/`/`ВП` X2-sync boundary before the next X2-affecting op, including direct `В/О` returns, or a stack lift that can reach a downstream consumer through direct or proved-indirect flow, unless the unique branch path has a previous stack-lift+X2 producer that this pass keeps and the shared scheduler proves the deeper stack difference is dead.
    `entry-stack-input-reuse` extends the same recall-removal proof across one
    direct call level. It propagates proved caller `Y/Z/T` register-value
    identities into a linearly modelled callee, intersects every stack slot at
    CFG joins, and clears facts on return. Calls without a proved target,
    unknown indirect flow, unmodelled callee operations, or observable
    recall-stack/X2 effects reject the rewrite. The `ПП`/`В/О` data-stack
    `call-entry-materialization-order` composes this proof with two other
    source-independent transformations. It may first use the existing
    helper-invariant proof to move a common recall from mixed before-call and
    after-return commutative sites into the helper tail, then reorder adjacent
    independent `П->X`/`X->П` copies so the helper's required value reaches X
    at every call. The entry recall is removed only by the ordinary bounded
    stack/X2 proof, and all three changes roll back atomically unless their
    combined IR is smaller than the original. A locally preferable root hoist
    remains the fallback when the complete composition does not win.
    contract is pinned separately by an emulator fact.

    These recall-removal guards read the shared `OpcodeInfo.stackEffect`
    profile, so stack-preserving, shifting, Y-consuming, exposing, and barrier
    opcodes are modeled consistently across passes.
    The shared X2 helpers also treat `К x?0 r` as a path-sensitive conditional,
    but unlike direct `F x?0` commands both edges preserve X2. On the proved
    jump edge they still drop only facts about a mutating `R0..R6` selector.
15. `stable-indirect-flow` — rewrites direct `jump/call/cjump` to indirect forms (`К БП`, `К ПП`, `К <cond>`) when a stable selector is already live in a register.
16. `preloaded-indirect-flow` — preloads a selector value into a spare stable register and rewrites repeated backward-direct numeric jumps/calls through that preloaded value; after rescue starts, subsequent proved shrinking rewrites are still accepted below the official window.
17. `indirect-memory-table` — rewrites direct `store/recall` into `К X->П`/`К П->X` when a stable selector maps to the indexed target cell.
18. `x2-noop-restore` — removes `.` when X2 value dataflow proves that `X`
    already contains the same hidden X2 value, including register aliases,
    register-memory aliases whose stored decimal/display facts prove that two
    different registers currently name the same visible value,
    normalized integer or fractional decimal digit-runs (`decimal:12:normalized`,
    `decimal:1.2:normalized`), signed digit-runs
    while number entry is still open (`decimal:-12:normalized`,
    `decimal:-1.2:normalized`), and the
    normalized zero from `Cx`; leading-zero runs are split
    (`X=decimal:2:normalized`, `X2=decimal:02:unnormalized`, likewise `-2`
    vs `-02`) so they do not satisfy the exact equality proof, but a separate
    visible-decimal proof can still remove `.` when the restored display value
    is the same and no later context-sensitive restore observes the raw X2
    mantissa shape. That restored-visible decimal proof also applies after a
    closed `ВП` exponent-entry context, so exact decimal exponent display
    shapes such as `1 ВП 8` can drop a no-op `.` after non-observing stores or
    gaps without promoting the exponent spelling to a general dot-safe value.
    The same proof accepts emulator-pinned dot-safe structural
    single-hex mantissas `A`/`B`/`C` after closed-context sign-pair modeling:
    when visible `X` and hidden X2 carry the same structural restore key, the
    trailing `.` is removable under the existing exposure guards. Unsafe
    structural digits (`D`/`F`), structural exponent shapes, and observable
    next-`ВП` contexts remain blocked. The structural VP-dot gap proof is now
    an inspectable scanner result carrying the source `ВП`, blocker, and
    non-empty preserving-command count, so downstream passes can share the same
    “at most one preserving command after `ВП`” rule. Stable `expr-key:*` equality now also
    feeds the free-standing restore proof after an explicit X-preserving X2
    sync, so a pure computed value already present in both visible `X` and
    hidden X2 can drop a later no-op `.` across preserving empty cells. The
    value proof also
    models closed-context `.` as a real X2-to-X restore, normalizing decimal
    facts only for visible `X`. Open number-entry dots are modeled separately
    as decimal separators: `1.` remains an open raw mantissa with
    `X2=decimal:1.:unnormalized`, and following digits such as `1.2` continue
    the fractional digit-run without making the separator itself a removable
    no-op restore. The value proof also treats `В↑` and `F0..FF` empty opcodes as
    X-preserving X2-affecting commands: when `X` is already proved, those
    opcodes sync the same fact into `X2`, including normalized visible values
    whose old X2 form had leading zeroes or came from a non-normal structural
    arithmetic display such as `A^2 -> 00` or `A * 18 -> 020`. A dot-restored
    leading-zero X2 form
    is deliberately not upgraded into an ordinary `ВП` mantissa source:
    `02; К{x}; .; ВП; 3` yields `22000` on the emulator, not `2 ВП 3`.
    When the same dataflow proves that `.` would keep the exact same
    `ВП`-entry source, the dot is removable before immediate `ВП` only if the
    explicit sign-source is also unchanged; signed-zero and unknown recall
    contexts therefore stay conservative. The dot is also removed when the next
    context-sensitive restore is reached only through a free-standing
    `КНОП`/`К1`/`К2` and `/-/` restore gap before `ВП`: emulator tests cover
    normalized and signed normalized mantissas in this exponent-entry shape,
    and store-backed sign sources where the dot-restored mantissa matches the
    original hidden mantissa used by `/-/ ... ВП`, while role-bearing display
    cells still block the shortcut.
    That restore-gap proof may cross a direct or proved-indirect `ПП` helper
    chain that reaches `В/О` through only nested transparent helper calls and
    restore-transparent empty/address cells; helpers that store, branch,
    restore X2, recurse, or expose another entry remain barriers. This
    transparent-helper proof is memoized per IR body and shared by the X2
    restore-gap scanners. The same backward restore-run scanner and
    direct-return context are used for closed-context `/-/` dot sources, so a
    transparent helper or orphan address-byte gap between the modeled
    sign-change and the candidate `.` does not reset the proof, while a helper
    that performs its own X2 restore still blocks it.
    A separate named previous-X2-sync scanner handles normalized/visible-decimal
    and dot-safe-structural escape hatches across proved X2-preserving gaps such
    as stable indirect conditionals: if `X` and `X2` carry the same normalized
    decimal fact, restore to the same visible decimal after raw X2
    normalization, or carry the same
    emulator-pinned single-hex `A`/`B`/`C` restore key, and the local gap back
    to the X2 sync contains no display-focused cell, `.` can still be removed.
    This escape hatch uses the
    same direct-return context as the `ВП` restore-gap and closed-context
    `/-/` source proof: transparent direct or proved-indirect helper chains may
    be crossed, while helpers that store, branch, restore X2, recurse, or expose
    entry state remain barriers. Display-byte gaps remain explicit.
    Closed-context `/-/` is modeled for
    proved normalized decimal `X == X2` facts, including zero, and for raw
    decimal X2 facts that restore to the same visible decimal after the sign
    toggle; this lets an immediately following `.`, or one reached only through
    free-standing `КНОП`/`К1`/`К2`, be removed unless it would shape a later X2 restore
    context. `ВП` after an open mantissa creates both a structural exponent-entry
    state and a separate VP/exponent context. `ВП` after a proved closed
    decimal X2 sync (`Cx`, `В↑`, direct conditional/`F Lx` fallthrough, or `F0..FF`,
    possibly through only `КНОП`/`К1`/`К2`) also becomes a structural
    exponent-entry state. Exact normalized scientific decimal X2 facts feed the
    same source proof as decimal mantissas after `.` restore without becoming
    ordinary mantissa shapes: `F 10^x(8); В↑; .; ВП; 2` proves `1E10`, and
    `1E-8; .; ВП; 2` proves `1E-6` while keeping `exponent:*:*:decimal`
    display metadata. Direct `X->П r` and `К X->П r` have a separate
    decimal store-splice proof: when the hidden X2 shape is a proved decimal
    mantissa, the following `ВП` gets the hardware-spliced source
    (`12; X->П; ВП` starts from `2`, `05; X->П; ВП` starts from `5`,
    `1.2; X->П; ВП` starts from `0.2`, non-zero integer tails that become all
    zero start from raw `0.` rather than normalized `0`, all-zero integer runs
    preserve their raw length, `-2; X->П; ВП` starts from `-9`, and signed zero
    starts from `-1`). Structural hex/super mantissas use the same immediate
    store-splice boundary as shape-only transient sources: the first structural
    display digit is removed (`FACE; X->П; ВП` starts from structural `ACE`),
    and closed structural exponent-entry shapes first pass through the shared
    restored-shape algebra (`hex-exponent:Г:2 -> hex:Г00 -> hex:00` for the
    immediate store splice). No decimal value or dot-safe restore fact is
    created. This proof is deliberately derived from the effective hidden X2
    VP-shape view, including exact decimal value facts materialized as display
    shapes for direct, known-indirect, and unknown-indirect stores, not from
    visible `X`, and it is not generalized to arbitrary X-preserving commands
    because the MK-61
    previous-command context changes what `ВП` restores. A proved `/-/` carries the same fact with the mantissa sign
    toggled; after a closed, value-proved decimal exponent-entry sync it also
    keeps the signed exponent shape (`5 ВП 3 F0 /-/` carries
    `exponent:-5:3:decimal`, and leading-zero forms stay shape-only metadata).
    Closed `/-/` can also use exact decimal display-shape equality when visible
    `X` and hidden X2 spell the same display through different shapes, for
    example `exponent:100:0:decimal` versus `mantissa:100:decimal`; that is a
    sign-source proof, not a new dot-safe restore proof. The same sign-source
    proof accepts mixed ordinary decimal value versus exact exponent
    display-shape equality in either direction. When hidden X2 is only the
    display shape it still emits only signed display-shape metadata plus a
    canonical stable expression key, not a hidden dot-safe decimal value; when
    hidden X2 is already a normalized decimal value, the signed value remains
    dot-safe.
    Stable sign-change keys whose operand is a proved decimal source
    (`expr-key:0B(decimal:...:normalized)`, including nested decimal-producing
    `expr-key:*` operands) are decoded back to the signed decimal value and
    display shape after a real X2 sync. Exact decimal display-shape sources,
    including scientific `exponent:*:*:decimal` forms, canonicalize to the same
    decimal source-key spelling before that sync boundary; raw leading-zero and
    non-decimal structural shape-source sign keys remain shape-only.
    Non-decimal structural sign changes still seed stable
    `expr-key:0B(shape:...)` facts for hidden-temp equality after an explicit
    X2 sync. The raw-X2 leading-zero path remains separate, so visible `2` with
    hidden `02` still produces hidden `-02`; a visible normalized decimal value
    can prove that sign source, but the hidden X2 spelling remains
    unnormalized.
    Zero is represented as a distinct `-0` mantissa shape rather than
    normalized away, including during open digit entry (`0 /-/`) and after
    closed zero syncs, because the emulator distinguishes `Cx /-/ ВП` from
    `Cx ВП` even though visible `X` normalizes both decimal values to `0`.
    Ordinary digits after an
    X2-preserving gap start fresh number entry, but `/-/` can still see and
    update that VP context. A non-zero exponent-entry form can also become a
    normalized decimal value fact after an X2-affecting, X-preserving sync
    closes it (`5 ВП 3 F0` proves `decimal:5000:normalized`,
    `1.2 ВП 3 F0` proves `decimal:1200:normalized`,
    `5 ВП 3 /-/ F0` proves `decimal:0.005:normalized`, and
    `5 /-/ ВП 3 F0` / `5 /-/ ВП 3 /-/ F0` prove
    `decimal:-5000:normalized` / `decimal:-0.005:normalized`, clearing the VP
    context). Hidden exponent forms that remain under observable VP context
    still do not become dot-safe value aliases; emulator probes show that later
    `.` can signal `ЕГГ0Г`. A separate shape lattice now tracks decimal
    mantissa and exponent-entry forms independently from value facts: for
    example unsafe `05 ВП 3` is preserved as `exponent:05:3:decimal` without
    granting a `decimal:*` equality fact, while safe `5 ВП 3` carries both the
    exponent shape and `mantissa:5000:decimal`. A closed-context `.` restore
    from a raw decimal X2 value such as `decimal:02:unnormalized` seeds the next
    `ВП` mantissa source from its restored visible value (`2`), while the raw
    display shape remains separate metadata and is not promoted into a general
    display-shape proof. Exact decimal display shapes can become normalized
    value facts only at a real X2-sync boundary: plain X2-affecting commands,
    branch-specific conditional syncs, and direct `В/О` returns copy the proved
    visible decimal display value into hidden X2, while active exponent-entry
    forms still remain shape-only. Direct conditional jump edges that preserve X2 remain
    conservative for ordinary `ВП` sources, but they carry the explicit raw
    decimal sign-source plus exact decimal display-shape and structural
    sign-shape metadata used by a following closed-context `/-/ ВП` sequence.
    Structural hex/super mantissas
    consumed by `ВП` become shape-only `hex-exponent:*:*` /
    `super-exponent:*:*` forms; exponent digits and exponent `/-/` update that
    structural context without creating decimal value facts. The construction is
    routed through the shared shape algebra, which can rebuild canonical
    mantissa facts, derive structural exponent-context sign toggles, derive
    closed-context mantissa sign toggles for synced structural shapes through
    the same restore-equality model, and compare structural exponent shifts
    that are pure display mantissa
    shifts (`hex:Г` through `ВП 2` is the same structural display shape as
    `hex:Г00`; `hex:Г ВП -2` is the same structural display shape as
    `hex:0.0Г`; shifted two-byte `super:FA` forms compare as the resulting
    hex-like display mantissa). `ВП` source comparisons now use the same
    source-key algebra for decimal mantissas and structural restore shapes,
    rather than separate exact-set checks. The `vp-splice` pass now queries a
    shared VP/X2 shape-transition helper for duplicate `ВП`, exponent
    separator, exponent sign-pair, proved-source restore runs before `ВП`,
    fresh-digit overwrite, and hard-overwrite cases; this keeps the local
    rewrite rules tied to the same shape/context model instead of
    reimplementing those booleans and source-equality checks inside the pass.
    A single `x2PlanVpSpliceAt` planner now combines those transition, source,
    terminal-scan, and sign-pair proofs into removable indexes plus a reason,
    so later VP/X2 and hex/super splice rules have one extension point rather
    than a new local branch inside `vp-splice`. Internally
    `x2PlanVpSpliceCandidatesAt` builds an ordered candidate list for the same
    priority sequence and carries each lower-level proof plan with its staged
    candidate; `x2PlanVpSpliceAt` simply returns the first removable candidate.
    The `vp-splice` pass consumes that ordered list directly, collects all
    removable candidates for the current program, prefers the widest candidate
    when multiple proofs start at the same removable cell, applies only
    candidates whose cells were not already claimed by an earlier selected
    rewrite, and reports per-stage cell counts in the optimization detail.
    This keeps overlapping VP/X2 proofs deterministic while making newly added
    shape-algebra candidates visible without adding a second local priority
    ladder.
    Adjacent `ВП`/empty-boundary decisions are planned through
    `x2PlanAdjacentVpBoundaryAt`, which covers duplicate `ВП`, exponent
    separator runs, and `empty + /-/` sign-entry boundaries from the shared
    shape-transition model. Proved-`ВП` restore
    decisions are planned through `x2PlanProvedVpSpliceAt`, which preserves the
    priority of source-proved restore runs over empty-run duplicate-`ВП`
    collapses while carrying both lower-level proof plans. Terminal restore
    decisions are planned through `x2PlanTerminalRestoreSpliceAt`, which keeps
    hard-overwrite and fresh-digit terminal scans as separate lower-level proof
    plans so the caller can stage them around sign-pair rewrites without
    duplicating scanner logic. Adjacent `/-/ /-/` decisions are planned through
    `x2PlanAdjacentSignPairAt`, which reports whether the proof came from an
    active exponent, an open mantissa before a proved `ВП`, or a closed
    context, and carries the VP source proof when that source is needed. The same shared VP-gap source analysis is also used for sign-pair
    decisions before a proved `ВП`; when the pass removes the sign-pair itself
    it requires the stricter shape-transition sign-pair flag, not the broader
    fallback sign-source proof used by recall/dot restore rewrites. Shared restore-run
    scanners now own both forward scans to a proved terminal opcode and backward
    scans before a known terminal index over free-standing
    `КНОП`/`К1`/`К2`/`/-/` cells, labels, address gaps, and transparent
    direct/proved-indirect return helpers; `vp-splice` consumes them for
    proved-`ВП`, fresh-digit, and hard-overwrite terminal rewrites, and
    `x2-dead-restore-before-overwrite` consumes the classifier form of the same
    scanner while keeping its stricter same-segment collection rule after
    labels. Later X2 passes can reuse the
    same blocked/terminal result instead of duplicating gap semantics.
    A companion VP restore-gap source analysis aggregates the `ВП` target scan,
    replacement-dot scan, sign-restore presence, proved source transition, and
    explicit sign-source equality; it also returns a named sign-restore source
    proof (`shape-transition`, source-match sign proof, non-zero shared
    sign-source, or no proof) instead of leaving consumers to repeat local
    sign-source intersections. `x2-noop-restore`,
    `x2-hidden-temp-restore`, `x2-literal-restore`, `vp-splice`, and the
    immediate-`ВП` recall-removal proof use this aggregate planner instead of
    open-coding the same `ВП` gap checks.
    Closed
    structural exponent-entry
    shapes also feed `ВП` source proofs through that restored mantissa form, so a
    later `.` restore of `hex-exponent:Г:2` exposes `hex:Г00` as the next
    structural mantissa source instead of dropping the context. The same
    algebra now has shape-only structural digit append/concat operations
    (`hex:8.7` + `hex:0Е` proves `hex:8.70Е`) with eight-display-digit
    bounds and no signed/fractional structural operand; either side may also
    be a pure decimal digit-run when the other side proves structural content
    (`hex:8` + decimal `02` proves shape-only `hex:802`, decimal `8` +
    `hex:1` proves shape-only `hex:81`) or a restored structural
    exponent-entry with a pure mantissa (`hex:A` + `hex-exponent:B:2` proves
    shape-only `hex:AB00`; `hex-exponent:Г:2` + decimal `05` proves
    `hex:Г0005`) without becoming a decimal value.
    Structural exponent closure, shift, and append are exposed at the
    `X2ShapeDataModel`/`X2MantissaDataModel` layer, so later `ВП`/X2 splice
    and hidden-temp passes can compose these proofs without round-tripping
    through string-shaped facts. Closed exponent display is also exposed as a
    data-model operation, preserving wide decimal exponent forms such as
    `exponent:1:10:decimal` instead of forcing every closure into a mantissa.
    The same model layer owns structural
    first-digit drop for store-splice sources, including closed exponent-entry
    forms such as `super-exponent:FA:2 -> hex:A00`.
    Exact decimal
    display-shape facts feed unary display-shape
    results and, when the unary result itself is proved exact, concrete decimal
    result facts: `exponent:5:-1:decimal` through `К {x}` yields both the
    displayed fractional shape and `decimal:0.5:normalized`. The same shape
    algebra exposes a closed display form for decimal exponent-entry facts
    without making them dot-safe hidden-X2 values: `exponent:5:3:decimal`
    closes to `mantissa:5000:decimal`, while wide scientific forms such as
    `exponent:100000000:2:decimal` close to `exponent:1:10:decimal` and remain
    error-prone shape metadata. Decimal display closure and structural
    exponent closure now feed one restored-display shape set, while stable
    source keys use the canonical source subset (for example
    `hex-exponent:Г:2` keys as `hex:Г00:mantissa`). VP first-digit splice
    sources and closed sign/source comparisons consume the same restored-display
    layer instead of rebuilding decimal and structural cases separately. The same
    restored-visible decimal extractor is used for binary concrete arithmetic
    operands, so shape-only decimal displays can participate in exact
    `+`/`-`/`*`/finite-division proofs and in the pinned structural
    hex-versus-decimal tables without making the original display-shape source
    a dot-safe X2 alias.
    The same exact display-shape proof can feed a following ordinary `ВП`
    through the restored visible decimal mantissa: a synced
    `exponent:1:8:decimal` re-enters `ВП` as mantissa `100000000`, enabling
    exponent separator/sign rewrites while still withholding any dot-safe
    `decimal:*` hidden-X2 alias.
    Restored visible-decimal comparisons also mix ordinary decimal value facts
    with exact decimal display-shape facts (`decimal:0.5:normalized` equals
    `exponent:5:-1:decimal`), while raw entry spellings such as
    `mantissa:0.5:decimal` remain shape-only and do not become exact restored
    values. It
    also models the
    X2-preserving first-command `ВП` first-digit splice as a structural source:
    a proved visible first digit, including one carried only as a normalized
    decimal value fact, and a proved hidden decimal/structural mantissa tail can
    form a new shape-only source (`hex:A` with hidden `hex:8A0` gives
    `hex:AA0`; hidden decimal `800` gives `hex:A00`) for the following exponent
    entry. Hidden structural exponent-entry tails use the same closed-display
    target helper (`hex:A` with hidden `hex-exponent:8.70:2` gives `hex:A70`;
    hidden `super-exponent:FA:1` gives `hex:AA0` or `hex:1A0` depending on the
    visible first digit). Hidden decimal exponent-entry tails can participate through the
    common closed-display helper only when they close to an ordinary mantissa
    digit run (`exponent:1:2:decimal` behaves like hidden `100`); fractional
    and wide scientific displays remain rejected.
    Decimal first-digit splice is exposed as a model operation too: decimal
    sources use their first non-zero digit, structural sources may contribute an
    exact leading decimal digit including `0`, signed-zero decimal sources are
    rejected, and negative decimal targets remain rejected. Dataflow feeds that
    operation with source and target mantissa models directly rather than
    converting through an intermediate digit-string rewrite.
    A common first-digit splice model now returns both decimal and structural
    results from the same source/target mantissa pair, so the `ВП` dataflow
    no longer has separate source/target walking logic for those two result
    families.
    Decimal first-digit plus decimal tail uses the same context rule for
    ordinary decimal exponent-entry facts: immediate `←→; ВП` inherits the old
    decimal tail (`800`), while an empty preserving gap can prove the current
    visible first digit plus the hidden tail (`3` with `800` gives `300`).
    For decimal source shapes the source digit is taken from the first
    non-zero significant digit of the restored absolute display, so delayed
    `-1; ВП` proves source digit `1` and delayed `-0.2; ВП` proves `2`.
    All-zero delayed sources are deliberately not promoted to ordinary decimal
    exponent-entry facts: on the emulator they stay zero instead of behaving
    like a freshly keyed `0; ВП`.
    Safe closed decimal exponent displays join that same decimal path when the
    closed display is a positive pure mantissa digit run (`3` with
    `exponent:1:2:decimal` also gives `300`); negative, fractional, and wide
    scientific closed displays are not used as decimal first-digit splice
    targets.
    Non-empty X2-preserving commands create a transient proof for the immediate
    `ВП`; a later empty command drops that transient source and proves a fresh
    source from the current visible `X`. Structural forms remain shape-only and
    are not used as decimal value or dot-safety evidence. Value-set membership
    checks for stable expression keys go through the same canonical structural
    source-key layer as value-set joins, so a legacy/raw
    `expr-key:...(shape:hex-exponent:...)` fact and the restored
    `expr-key:...(shape:hex:...:mantissa)` spelling are treated as the same X2
    computed value without promoting either shape to a decimal alias. The same
    stable-key layer can evaluate nested `expr-key:*` operands back into
    proved decimal/display-shape facts when every opcode and operand is already
    covered by the concrete evaluator; for example an `F pi` key can feed
    integer-part proofs, and a structural `К |x|` key can feed a following
    `К ЗН` proof through its canonical shape. Unproved hex/super expressions
    remain opaque. A real X2 sync boundary (`В↑`, X-preserving `F0`..`FF`,
    direct/loop/proved-indirect fallthrough, `В/О`, direct `П->X`, or proved
    indirect `К П->X`) materializes the stable-key decimals and display shapes
    that this evaluator can prove into hidden-X2 facts, so computed stable
    values stay structural before the sync but become ordinary restore evidence
    after the calculator would have copied visible X into X2.
    The same
    canonicalization is applied after register-dependency and address-local
    opaque-expression cleanup, when sync/preserve transfer functions carry
    visible X/X2 value facts forward, and when stack copies move value facts
    through `Y`, so surviving stable `expr-key:*` facts do not drift back to
    raw structural spellings after selector mutation, calls, backedges, empty
    plain opcodes, or `X↔Y`/`Y->X` stack shuffles. X2-preserving transfers that
    carry register value/shape memory clone it through this canonical layer
    instead of sharing raw memory objects, including labels, empty/plain
    opcodes, dot/sign/VP entry transitions, stack moves, and conditional/return
    close paths. Direct and proved-indirect stores also materialize ordinary
    decimal value facts when no more exact visible shape is already known, proved
    stable-key decimal values, and display/structural shapes into register
    value/shape memory, so later recall and recall-elimination proofs see the
    same facts without waiting for an actual recall sync. If a join or older
    path still has only value-memory, recall-elimination shape proofs derive
    exact decimal display facts from normalized decimal values and
    display/structural facts from stable keys instead of requiring a separate
    shape-memory fact; raw leading-zero decimal values remain non-exact display
    sources. State-level restore-safety and
    same-X/X2 shape predicates use the same effective-shape view: explicit shape
    facts and stable-key shapes win, while ordinary decimal value facts are
    exposed as fallback display shapes only when no more exact visible shape is
    known. This lets a stable
    `expr-key:*` value prove structural or dot-safe structural context even
    when the explicit `xShape`/`x2Shape` set is empty. Shared value/shape
    comparison helpers and CFG/register-memory joins use the same effective
    value/shape sets; hidden-X2 synced joins additionally apply the same
    leading-zero normalization as a real X2 sync. Real X2-syncing commands use
    that fallback too, so a value-only `X=decimal:*:normalized` materializes the
    corresponding hidden X2 display shape when no more exact visible shape is
    known. This preserves proved plain-decimal fallback shapes, stable-key
    decimals, and display/structural shapes when one path has already materialized them and another still carries only the value or stable key. Raw decimal
    spellings remain exact facts, so leading-zero X2 values such as `02` still
    do not merge with normalized `2`. The proved decimal
    first-digit source is visible to `vp-splice`, so an empty separator and a
    cancelling exponent sign pair before that `ВП` can be removed together. It
    also carries exact emulator-pinned single-digit hex
    arithmetic tables as decimal value proofs. `F x^2` has a unary
    single-significant-hex-digit model: leading zeros before the digit are
    accepted, the display shape keeps the ROM spelling (`A^2` has normalized
    value `0` but display shape `00`), and verified scaled `B`/`C`/`D` forms
    are modeled as the base square shifted by twice the decimal exponent or
    trailing-zero scale (`B0^2 -> 1000`, `BE-2^2 -> 1E-3`). Scaled zero-square
    spellings use separate emulator-pinned display rules: exponent-entry
    `A` preserves the raw zero width/significant exponent (`AE2^2 -> 000000`,
    `AE-2^2 -> 0E-3`), while scaled `E`/`F` forms normalize to ordinary
    display zero. A later explicit X2 sync records the normalized
    hidden restore shape for non-normal decimal displays (`00 -> 0`,
    `020 -> 20`), while signed zero remains sticky as `-0`; this same
    normalization is applied to plain X2-affecting opcodes, direct conditional
    and counted-loop fallthrough syncs, and direct `В/О` return syncs. Operand order remains part of the binary
    proof. For `+` and `-`, a single `A`/`B`/`C`/`D`/`E` hex digit paired with a
    proved decimal operand `0`..`18`, or with another verified single
    `A`/`B`/`C`/`D`/`E` hex digit, uses the verified operand-order-specific table,
    including cases such as `Г + 4 -> 17`, `3 + С -> 5`, `A + B -> 5`,
    `A + 18 -> 28`, `18 - B -> 23`, `Г + Е -> 11`, `С - 2 -> 0`,
    `0 - С -> -2`, and `A - Е -> -4`;
    single-nibble structural hex exponents with `E1` have their own pinned
    operand-order-specific `+`/`-` display model as well (`ГE1 + 1 -> 31`,
    `AE1 + 1 -> 01`, `BE1 - 10 -> 00`, `10 + AE1 -> 10`,
    `10 - BE1 -> -100`) instead of being treated as ordinary decimal
    exponent values;
    `+`/`-` now use the same product-backed value/display-shape proof path as
    `*`/`/`, so future hex/super arithmetic extensions cannot split numeric and
    display evidence by accident. Negative structural exponents are accepted
    through `E-9` only when that shared exact-display gate can prove the MK-61
    result shape: `ГE-7 + 9 -> 9.0000013`, `ГE-8 + 0 -> 1.3E-7`, and
    `0 - ГE-9 -> 3E-9` are modeled, while over-wide rounded displays such as
    `ГE-8 + 1 -> 1.0000001` stay out of value rewriting.
    The regular `F x^2` value model can then derive follow-on
    values such as `1`/`4`/`9`. Stable `expr-key:*` proofs keep
    operand order whenever either operand is structural for arithmetic opcodes,
    even for otherwise commutative `+`/`*`, because MK-61 structural arithmetic
    can distinguish `A * 16` from `16 * A`; structural bitwise `К∧`/`К∨`/`К⊕`
    still sorts operands through the commutative mantissa-nibble model.
    Structural operands are also withheld from the
    ordinary decimal evaluation branch while the structural table is being
    evaluated, so shape evidence such as `hex:A` cannot leak a false decimal
    `10` into the same proof. Exact structural decimal displays such as
    `hex:123` may still enter the decimal branch, while non-normal spellings
    such as `hex:0123` stay shape-only. When stable expression keys are joined
    back into hidden `X2` shape facts, only the materialized `expr-key` shapes
    are normalized as an X2 sync; an explicitly tracked raw hidden shape such as
    `02` or `01.2` remains raw. Signed-zero display evidence is carried by the
    shape lattice itself and does not force a separate stable `expr-key` when
    the value is already proved as normalized zero. The verified
    single-hex-digit multiplication table is also operand-order-specific:
    `A`/`B`/`C`/`D`/`E` in `Y` is modeled for pinned decimal right operands
    `0`..`18`, preserving display shape such as non-normal
    `A * 16 -> 000` and `B * 17 -> 043`; with a hex digit in `X`, verified `A`/`B`/`C`/`D`
    behave as decimal-times-ten display results for `0`..`18` while `E` gives zero. Verified
    hex-pair products `A`..`E` by `A`..`E` are also modeled with their observed
    display spelling, including non-normal `A * A -> 00` and `B * Г -> 10`.
    Division has separate emulator-pinned tables for `A`..`E` divided by
    decimal `1`..`18`, decimal `0`..`18` divided by `A`..`E` where the emulator
    does not signal `ЕГГ0Г`, and `A`..`E` divided by `A`..`E`, with
    display-shape preservation; for example `Г / 8 -> 1.625`,
    `A / 10 -> 0E-1`, `Е / 17 -> 8.2352941E-1`, `16 / B -> 9.2525252`,
    `15 / E -> 0.2292929`, `A / Г -> 4E-1`, `С / B -> 1.2525252`, while
    error cases such as `10 / A -> ЕГГ0Г` and `A / С -> ЕГГ0Г` stay outside the proof.
    Hidden X2
    remains the right operand until an explicit sync, so literal/scratch restore
    rewrites consume these table facts only after a later X2-syncing command. A
    second verified family covers structural `A`..`E E-n` exponent arithmetic
    without promoting unsupported hex/super shapes into ordinary decimal values.
    Addition/subtraction is formulaic only for emulator-pinned decimal operands
    (`0`..`18`) and the exact negative structural exponent range `-3..-1`,
    proving cases such as `BE-2 + 0 -> 1.1E-1`,
    `ЕE-2 + 6 -> 6.14`, `BE-2 - 17 -> -16.89`,
    `17 - BE-2 -> 17.05`, `ГE-3 + 9 -> 9.013`,
    `9 + BE-1 -> 10.1`, and `9 - BE-3 -> 9.005`. Explicit `E0`
    addition/subtraction is routed through the closed single-hex-digit
    operand-order model (`AE0 + 9 -> 19`, `9 + AE0 -> 3`,
    `ГE0 - 9 -> 4`, `9 - ГE0 -> -4`), and `E1` uses a separate pinned
    operand-order display model. Left-side integer hex mantissas also have a
    structural carry-normalization proof for addition before the decimal operand
    is applied when the left source is a direct integer hex mantissa, matching
    the documented right-to-left carry rule (`9AЕ + 1 -> 1015`, `A0 + 1 -> 101`).
    The proof uses direct-source provenance, so exponent-entry displays such as
    `AE1 -> A0` stay on their pinned exponent path instead of being mistaken for
    explicit `hex:A0`. That direct-source provenance is preserved through
    structural `ВП` sources and closed structural sign-source `/-/` transfers
    as part of the normal hidden-X2/stack dataflow, so a later binary operation
    can still distinguish a real direct `Y = hex:A0` from an exponent-derived
    display after the structural context has been consumed. Proved indirect
    conditional edges, stable indirect stores, and unknown indirect-store memory
    clears also preserve the direct visible `X/Y` shape metadata; they may affect
    memory or X2 sync facts, but they do not by themselves rewrite the visible
    stack values that the later carry proof consumes. A plain operation that
    computes a proved calculator display shape now also seeds `xDirectShape`
    from that result, so a structural result such as `К |x|` removing the sign
    from `hex:-9AЕ` can feed the same later carry proof as a directly loaded
    `hex:9AЕ` operand. Proved structural `/-/` results seed the same direct
    provenance only when the result is a structural mantissa; structural
    exponent-entry forms stay out of `xDirectShape`. Direct and proved
    stable-indirect recalls also rehydrate structural mantissa shape-memory as
    direct visible-X provenance, while exponent-entry shape-memory remains only
    a structural shape fact. Closed-context `.` restores seed the same direct
    provenance only for exact all-structural dot-safe single-hex mantissas
    (`A`/`B`/`C`); mixed, exponent-entry, `super`, decimal, and unsafe
    structural restore shapes remain shape-only. This is still direct
    display-shape provenance, not a conversion of arbitrary hex/super shapes
    into decimal values.
    The same proof also covers a right-side structural operand when the value is
    still marked as a direct integer hex mantissa through `xDirectShape`; a
    plain `xShape` match is not enough. It is deliberately absent for
    non-direct right-side structural operands, `F` nibbles, `super:*`,
    fractional forms, closed exponent-entry forms, and over-wide carries, so it
    does not turn arbitrary structural displays into decimal values.
    Left-operand multiplication/division now scale the
    already pinned single-hex product/quotient by the verified structural
    exponent range `-3..9` while preserving the MK-61 display shape, so cases
    such as `ГE-1 * 5 -> 5.3`,
    `BE-1 * 18 -> 05.4`, `AE-3 * 1 -> 0E-3`,
    `CE1 * 16 -> 9040`, `ГE-2 / 2 -> 6.5E-2`,
    `BE-3 / 18 -> 6.1111111E-4`, `ГE1 / 8 -> 16.25`,
    `ГE2 / 16 -> 81.25`, `BE5 * 18 -> 05400000`,
    `BE6 * 18 -> 0.54E8`, and `BE9 / 18 -> 6.1111111E8`
    share one product-shift model rather than per-exponent tables. Raw
    positive shifts that overflow the eight visible mantissa digits now keep
    the MK-61-style exponent display shape instead of normalizing the mantissa
    (`054000000 -> 0.54E8`, not `5.4E7`). `E10+` is still left outside this
    verified range until its display behavior is pinned separately.
    Right-operand exponent multiplication has its own scaled model because the
    MK-61 collapses `A`..`D` to the same decimal-times-power-of-ten factor and
    `E` to zero, so `16 * AE-3 -> 1.6E-1`,
    `18 * BE-1 -> 18`, `1 * AE0 -> 10`, `18 * ГE1 -> 1800`,
    `18 * ГE5 -> 18000000`, and `18 * ГE8 -> 1.8E10`
    are proved without an `E-2`-only table. Right-operand exponent division
    now scales the emulator-pinned `E-2` display quotient by the inverse
    structural exponent shift, preserving raw display spellings, with cases such
    as `12 / ГE-3 -> 0000`, `18 / BE-3 -> 9434.3434`,
    `18 / BE1 -> 9.4343434E-1`, `16 / ЕE-1 -> 05.292929`,
    `18 / ГE5 -> 9.6E-5`, and `18 / BE9 -> 9.4343434E-9`;
    error pairs such as `1 / AE-2` and `3 / CE-2` stay opaque.
    Each operand order uses only its own emulator-pinned
    results and records display shape independently from normalized value shape,
    so later store/recall/`ВП` context stays equivalent to the MK-61 display
    state.
    Reverse decimal/hex division has a separate emulator-pinned table for
    selected decimal `0..9`/`18` left operands and structural `A`..`E` right
    operands; `ЕГГ0Г` pairs and unsupported display forms remain absent from the
    proof lattice.
    This is not a
    general wide multiply/divide, borrow, right-operand carry, or
    decimalization rule.
    Structural `К |x|` removes the sign from canonical hex/super mantissa or
    closed exponent-entry restore shapes while preserving hidden X2; when the
    resulting visible shape is a decimal-only exact display, it also seeds the
    matching normalized decimal value and exact display shape. Non-exact raw
    spellings and non-decimal hex/super forms remain structural-only.
    Structural `К [x]` and `К {x}` use the same exact-display operand proof for
    canonical decimal-only hex/super mantissas and closed structural exponents:
    their visible result is recorded as a normalized decimal plus the resulting
    calculator display shape, including signed fractional exponent displays.
    This is still a visible-computation proof, not a dot-restore proof or a
    general hex/super decimalization rule.
    Structural `К ЗН` has a narrow emulator-pinned value model:
    canonical hex mantissas or closed structural exponent mantissas whose first
    significant nibble is `1..E` seed exact decimal `1`/`-1` facts plus the
    matching decimal display shape; `super:FA..FF` mantissas and direct-origin
    non-negative `super-exponent:FA..FF:*` facts seed exact decimal zero.
    Direct-origin proofs also suppress the redundant stable expression keys for
    the register/display-shape source they cover, and recursive stable-key
    evaluation passes the same direct-shape fact through unary expressions.
    Stable-key canonicalization preserves that pinned source for `К ЗН` instead
    of collapsing it to the constructed `hex:*` mantissa spelling.
    Constructed `super` exponent-entry contexts remain separate because
    `FA; ВП; 2; К ЗН` is not display-equivalent to direct `FAE2; К ЗН`.
    Other `F`-leading structural forms remain opaque. Closed-context `/-/`
    on a proved shared structural X/X2
    source is still shape-only, but it also emits a stable `expr-key:0B(...)`
    fact keyed by the canonical restored structural source. Exact decimal-only
    structural displays use a decimal source key and can materialize the signed
    decimal result after a later real X2 sync; decimal exponent-display sources
    and structural exact-display sources can also share that closed `/-/`
    source without making the structural source dot-safe. Raw decimal mantissas
    and non-decimal hex/super shapes remain structural keys. Decimal display-shape-only sign sources use the same key model.
    The proof first materializes stable `expr-key:*` display shapes into the
    same shape algebra, so a computed value whose only concrete form is inside
    a stable key can still seed the signed decimal/structural X2 state without
    requiring a separate explicit `xShape`/`x2Shape` fact.
    That lets repeated structural or display-shaped sign toggles meet in hidden-temp
    dataflow after an explicit X2 sync without promoting either side to a
    decimal value. These are structural display proofs only: they still refuse
    hex/super arithmetic, carry, or decimalization proofs.
    Structural equality uses canonical shape reconstruction, so equivalent
    hex/super spellings compare as the same shape without becoming decimal
    values. Structural concatenation is also represented as a model/set-level
    primitive: pure structural digit mantissas and pure decimal digit runs can
    combine into shape-only hex/super results across whole shape sets, while
    signed tails, fractional tails, ambiguous sources, and too-wide displays
    produce no fact rather than an unsafe decimal value. A shared structural
    restore primitive can also recover the source-side structural mantissa when
    the visible side proves the same exact decimal display (`exponent:1.23:-1`
    can prove source `hex:0.123`) without making that structural source
    dot-safe. Shape-set joins and equality checks use the same canonical
    spelling, so branch-merged structural `ВП`/restore proofs do not split on
    formatting. The shared VP-source helpers use the same materialized
    stable-key shapes after X2-sync boundaries: computed decimal display shapes
    can seed exact `ВП` mantissas, and computed structural shapes can seed
    structural `ВП` sources, even when the concrete form exists only inside an
    `expr-key:*` value fact. First-digit `ВП` splices use the same materialized
    source/target shapes across X2-preserving commands, so a computed stable-key
    `X` shape can provide the leading digit and a computed stable-key hidden X2
    shape can provide the mantissa tail. The first-digit splice is a
    model/set-level shape-algebra primitive consumed directly by the dataflow
    VP-source builder, matching the structural concat set primitive while
    preserving the rule that decimal-source plus decimal-tail cases do not
    become structural facts. When an existing decimal or structural `ВП`
    exponent context is preserved across the gap, the structural path also
    exposes a non-negative raw exponent mantissa as a splice target alongside
    the closed display form, so `hex:A` plus `hex-exponent:8.70:2` can prove
    both the raw `hex:A.70` context source and the closed `hex:A70` display
    source without promoting either one to a dot-safe value. Negative exponent
    targets stay on the closed-display path because replacing the first digit
    before and after a right shift is not equivalent. Store-backed,
    direct-flow, and proved indirect-flow `ВП` splice helpers use the same effective-shape source, so
    they do not require a separate explicit shape fact when a stable `expr-key:*`
    already carries the decimal or structural display form. Signed-zero decimal mantissas (`-0`, `-0.0`, etc.) are kept as
    `errorProne` shape facts, not dot-safe decimal facts; shared signed-zero
    shapes can feed `ВП` source proofs after X2 sync or closed `.` restore,
    but never become ordinary decimal zero. Shared decimal exponent display
    shapes also survive closed-context `/-/` as signed display-shape facts
    without value promotion: `exponent:100:0:decimal` can become
    `exponent:-100:0:decimal` and `mantissa:-100:decimal`, but the presence of
    the exponent-entry shape keeps later `.` restore safety conservative. When a true merge sees
    different structural spellings with the
    same restored display mantissa (`hex-exponent:Г:2` vs `hex:Г00`), the join
    keeps that restored mantissa as a structural-only fact for `X`, `X2`, `Y`,
    `ВП` sources, and shape memory; identical straight-line facts are not
    expanded into aliases by themselves.
    Visible `xShape`/`yShape` joins also keep a shared exact decimal display
    when direct shape intersection is empty (`exponent:100:0:decimal` meeting
    `mantissa:100:decimal` keeps `mantissa:100:decimal`). That rule is not used
    for hidden `x2Shape` or shape-memory joins, so an error-prone hidden
    exponent display is not promoted into a dot-safe mantissa alias merely
    because another path had the same visible display.
    Closed structural exponent shapes become fresh `ВП`-entry sources only
    after X2 value/shape dataflow proves the same structural restore-shape is
    visible in both `X` and hidden `X2`; the source is the restored mantissa
    shape (`hex-exponent:Г:2` seeds `hex:Г00`, and negative shifts such as
    `hex-exponent:Г:-2` seed `hex:0.0Г`), not a decimal value and not the old
    exponent-entry marker.
    Closed-context `.`
    restores carry structural hex/super hidden X2 shapes forward as structural
    `ВП`-entry sources, including when that hidden shape exists only inside a
    stable `expr-key:*` value fact, and carry signed-zero decimal shapes
    forward as `-0` `ВП`-entry sources, while dot-restored leading-zero
    decimal forms are still not promoted to ordinary mantissas. Preloaded `П->X r` constants
    seed the same lattice: ordinary decimal/scientific constants with a one- or
    two-digit exponent become `decimal:*` facts and display-accurate decimal
    shapes. Ordinary decimal displays seed `mantissa:*:decimal`, while wide or
    small scientific decimal displays seed `exponent:*:*:decimal` rather than
    fake ordinary mantissas. Longer display-glyph runs such as `8Е000000`,
    hex-like display mantissas, and `FA`..`FF` super forms become
    structural-only `hex:*` / `super:*` shape facts. Structural
    preloads with a Latin `E` exponent marker (`ГE-2`, `FAE2`) seed
    shape-only `hex-exponent:*:*` / `super-exponent:*:*` facts; Cyrillic `Е`
    remains a display digit. Until those shapes are separately proved dot-safe,
    hex/super/display shapes remain structural only. Decimal and structural
    exponent-entry forms now close through one display-shape primitive:
    decimal entries produce exact decimal display shapes, while `hex`/`super`
    entries produce restored structural mantissas without decimal value
    promotion. Structural concatenation can consume those closed decimal
    exponent displays only when the closed display is a pure digit run; wide
    scientific and fractional displays remain rejected.
    The `ВП .` exception is modeled as a separate
    context-sensitive structural proof: if the active structural `ВП` context
    closes to a mantissa whose first significant nibble is `D`/`Е`, a following
    `.` reached through address-byte gaps and at most one role-free
    X2-preserving non-empty command can be removed when its result is
    immediately overwritten. The proof checks the resolved structural mantissa,
    so an already-closed/joined `hex:*:mantissa` fact and its
    `hex-exponent:*:*` spelling are treated equivalently; decimal shapes remain
    outside this exception. This does not turn the shape into a general
    dot-safe value. `ВП /-/` is modeled as a
    signed exponent restore that materializes decimal value/display facts or
    structural exponent shapes in `X` and hidden X2 while preserving the active
    VP context; a later empty-op `ВП` can therefore splice a fresh first digit
    into the same signed decimal or structural order. `super:*` is narrower than `hex:*`: only optional-sign
    `F[A-F]` slot forms
    stay in the super lattice; other structural displays stay hex-only or
    unknown. Set-level shape proofs first canonicalize and drop invalid shape
    facts, including malformed decimal mantissas. Wide scientific decimal
    mantissas such as `100000000` remain valid only as exponent-entry sources,
    not as ordinary mantissa facts. Shape-memory stores only validated canonical
    structural spellings: unknown/invalid display shapes are dropped before they
    can be recalled as proof facts, while equivalent hex/super display shapes
    still join after store/recall proofs; active decimal and structural
    exponent-entry/VP contexts use validated canonical mantissa/exponent
    constructors, so invalid entry text, structural shapes, or malformed
    exponents cannot survive as splice proofs or single-fact shape safety claims.
    Dot restore and X2 sync
    shape normalization use the same canonical set layer, so legacy invalid
    shape facts cannot be reintroduced while visible `X` is rebuilt from hidden X2;
    during linear open decimal entry a repeated `.` is modeled as the MK-61
    no-op continuation of the same mantissa (`1 . 2 . 3 -> 1.23`), while a
    CFG entry to that `.` still remains a closed-context X2 restore and the
    following digit starts fresh input.
    structural VP context is not considered plain closed
    context by `.`/`/-/` rewrite guards. Closed-context
    `/-/` without a proved decimal, opaque, structural shape, or VP context stays
    unknown. The pass accepts either a
    safe dot-restore gap or a CFG-proven immediate no-op form after an
    X2-affecting sync such as `П->X r`/`Cx`/conditional fallthrough/direct
    `В/О` return, and refuses display/raw/context-sensitive follow-up
    `.`/`/-/`/`ВП` cases. The context-sensitive follow-up check uses the shared
    CFG-aware X2 exposure walker: direct and proved-indirect branches are
    followed path-sensitively, while opaque flow remains conservative. The
    VP-follow-up checks use the shared X2 restore-gap scanner: free-standing
    `КНОП`/`К1`/`К2` and `/-/` cells, marker labels, and transparent
    direct/proved-indirect return helpers are interpreted the same way by
    `x2-noop-restore`, `vp-splice`, and
    `x2-dead-restore-before-overwrite`; role-bearing/display-sensitive cells
    remain barriers. The
    VP-source escape keeps ordinary mantissa sources and sign mantissa sources
    as separate key sets, so a raw decimal dot restore can expose visible
    mantissa `2` for `ВП` while still proving that a following sign-gap `/-/ ВП`
    sees the raw sign source `02`.
19. `x2-dead-restore-before-overwrite` — removes a safe context-sensitive
    `.`/`/-/`/`ВП` restore, plus adjacent free-standing `КНОП`/`К1`/`К2`
    separators, when a following hard X/X2 overwrite such as `Cx` destroys the
    restored `X` before it can be observed. Consecutive same-segment dead
    restores and free-standing separators are removed as one run through the
    shared X2 restore-run terminal scanner, while labels split the collected
    run and orphan address-byte cells are transparent but preserved. `.`
    requires a closed dot-restore value context, including proved decimal
    exponent-entry/`ВП` display context, with a proved decimal X2 value, an
    emulator-pinned single-hex A/B/C structural mantissa, or the same shared
    dot-restore safety proof used by `x2-noop-restore` (for example an
    immediate sync or closed sign-change dot source); unsafe structural
    hex/super contexts remain rejected unless the separate VP-dot proof proves
    the immediate `ВП` mantissa source. Active decimal/exponent-entry `.`
    cells are also dead when the
    following hard overwrite destroys that input context before observation. A bare `reg:r` fact after only an X2-preserving gap is
    intentionally rejected because a preloaded hex or non-normal register value
    can make `.` signal `ЕГГ0Г`. `/-/` may also be removed from open mantissa, active
    exponent-entry, or VP/X2 restore contexts because the following hard
    overwrite destroys both the restored X and the toggled X2. The following
    hard overwrite may sit after orphan address-byte cells or a direct/proved-indirect return-helper chain
    only when every nested helper is restore-transparent; display-sensitive separator cells are not
    transparent and are not removed from a same-segment dead restore run. A direct `П->X r` or proved stable-indirect
    `К П->X R7..Re` is treated as a terminal overwrite for an earlier dead
    restore, and as the same kind of dead X/X2 producer before a later hard
    overwrite, but only when the shared stack-exposure proof shows that the
    recall's stack lift cannot reach a later stack consumer or the shared
    replacement stack scheduler proves a previous kept stack/X2 producer already
    supplied the same visible value in `Y`. Free-standing
    stack-shifting plain opcodes whose metadata says they affect X2 and replace
    `X` are also terminal overwrite endpoints for earlier dead restores, and
    are themselves deleted before a later hard overwrite only when their
    produced `X` is not observed and their implicit stack lift is dead or
    already covered by that same duplicate-`Y` producer proof.
    `ВП` may also be removed from a structural
    hex/super `vpEntryShape` source, including one produced by an immediate
    direct/proved-indirect store-splice, a direct or proved-indirect `В/О` return continuation or the fallthrough side of a direct conditional/`F Lx`
    loop, or from an already active VP/X2 restore context, when the following
    overwrite destroys its visible result; the conditional jump edge does not
    invent such a source, and structural sources outside the pinned A/B/C
    mantissa set are not treated as dot-safe. Closed structural exponent sign restores are treated as structural
    shape-only `/-/` restores here: removable before a hard overwrite, but never
    promoted into decimal or dot-safe facts.
    This pass requests the register value-memory layer and also consumes decimal preload facts from `П->X r` metadata:
    direct stores of proved decimal `X` facts seed remembered `decimal:*` facts
    for later recalls, joins keep only facts common to every path, and unknown
    indirect stores clear the memory. Hex-like preload facts remain shape-only,
    so they do not make `.`/`/-/` dead-restore candidates.
20. `x2-hidden-temp-restore` — replaces a direct or stable-indirect proved scratch recall with `.` when X2 already carries the same value and either the `.` restore gap, a CFG-proven immediate X2 sync, a normalized decimal source fact already synced in X2 through a display-free local gap, a raw decimal X2 fact or exact decimal display-shape fact whose restored visible value equals the stored scratch value, a dot-safe decimal `mantissa:*:decimal` shape already restored by X2, an opaque `expr:<step>` or stable `expr-key:*` computed value, including one produced by a whitelisted pure X or X/Y computation and then explicitly synced into X2, an emulator-pinned dot-safe structural single hex mantissa (`A`/`B`/`C`) with the same restored shape already in X2, or a modeled closed-context `/-/` dot source through only free-standing `КНОП`/`К1`/`К2` empty ops and address-byte gaps is available, while also proving the recall stack lift is unobserved or already supplied by a preceding stack/X2 producer whose visible `X` and `Y` facts are the same and whose deeper stack shift cannot reach a later consumer. A dead scratch store whose source is `reg:r` or an `expr-key:*reg:r*` value can also be matched after a later X2 sync of the same source, but only through a path-aware proof that every reaching path from the store to the scratch recall keeps every referenced register intact; straight-line code, direct/loop/proved-indirect conditional paths that either skip the recall or preserve the referenced register, transparent direct/proved-indirect return helpers, including nested helper calls, that may read but do not overwrite or mutate the referenced register, and preserving cells are allowed, while stores to a referenced register, indirect stores with unknown or matching targets, mutating `R0..R6` indirect selectors that are themselves dependencies, loop-counter mutation on a referenced register, recursive helper cycles, and unknown flow barriers keep the old scratch recall. Stable `expr-key:*` operands may come from canonical structural shape sources, canonical exact decimal display-shape sources, decimal/register facts, and producer-local `expr:<step>` facts in unary, binary, or closed-context expressions; binary opaque operands are used only when that operand lacks a more stable source name. This lets a repeated pure operation over the same restored hidden temporary prove the same computed value without falling back to unrelated opaque producers; equivalent hex/super display forms such as `hex:Г ВП 2` and `hex:Г00`, exact scientific decimal display forms such as `exponent:1:8:decimal`, or shape-only ordinary decimal mantissas can also prove equality without promoting either source to a decimal value or dot-safe restore source. Stable constant stack producers such as `F pi` seed both the documented decimal/display-shape proof and the stable key, and nested stable keys are decoded back into concrete facts only when the shared evaluator can prove the result. For computed decimal/scientific temporaries, an explicit X2 sync plus exact decimal display-shape equality can discharge the unsafe-shape guard for the replacement dot; stable `expr-key:*` shape materialization now participates in the same restored-display and dot-safe shape comparisons, so an explicit shape set is not required when the key itself proves the shape. The dot itself is still admitted only by the normal dot-safety/immediate-sync proof. For computed structural temporaries, a synced `expr:*`/`expr-key:*` plus structural restore-shape equality can make the replacement `.` safe even though the shape remains non-decimal; path-sensitive conditional, loop, and direct-return syncs use the same normalized hidden restore shape as plain X2-affecting syncs, so non-normal structural decimal displays such as `A^2 -> 00` can still remove scratch recalls after the sync. Plain structural preload/register aliases that merely survived in X2 stay conservative outside the pinned `A`/`B`/`C` dot-safe set unless the VP-source escape proves that the inserted `.` immediately recreates the same structural `ВП` mantissa source and no sign restore gap intervenes. The VP-source escape uses the shared restore-gap scanner, so a transparent direct/proved-indirect return helper between that gap and `ВП` is allowed when the helper body cannot observe the restore; it also accepts the recall-removal VP-shape proof when replacing the scratch recall with `.` recreates the same mantissa source for the immediately following `ВП`. The raw decimal case covers visible-only leading-zero forms such as `01.2 -> 1.2`; it remains blocked when removing the recall would expose a following context-sensitive `.`/`/-/`/`ВП` restore that can observe the raw mantissa shape. The scratch-store proof can cross direct conditional/loop fallthrough syncs, proved stable-indirect conditional fallthroughs that do not mutate dependency registers, and direct/proved-indirect return helper chains that only read dependency registers; it can also use stable source facts from the dead scratch store when register-memory is too conservative. Mutating indirect-store selectors now invalidate dependent `expr-key:*reg:r*` memory facts, while stable selectors preserve them. This lets later DSE remove now-unused scratch stores.
    Signed VP-source escapes are admitted only when the shared proof shows the sign restore comes from the same explicit/nonzero source; broader structural sign-source proofs remain conservative because replacing a scratch recall with `.` changes the operation that feeds `/-/ ВП`.
21. `x2-literal-restore` — replaces a repeated explicit numeric literal with
    `.` when X2 value dataflow proves the same normalized decimal value is
    already in the hidden X2 register, the dot-restore gap is safe (or CFG
    proves the literal starts immediately after an X2 sync, including direct or
    proved-indirect `В/О` continuations, a normalized decimal fact survives through a
    display-free local gap such as a proved stable indirect conditional, or a
    modeled closed-context `/-/` reached through only free-standing
    `КНОП`/`К1`/`К2` empty ops), and removing number entry cannot
    expose a consumed stack lift unless the shared stack/X2 proof shows the
    pre-literal `X` and `Y` already hold the same value/display shape and the
    deeper stack shift is unobservable. The pass uses the shared closed
    dot-restore value-context guard, so a closed decimal or structural `ВП`
    context can reuse an exact restored decimal display shape for a repeated
    literal that does not itself contain `ВП` (for example `5 ВП 3; X->П; X->П;
    5000` can become a single `.`). Runs that contain their own `ВП` still
    require the older closed plain context, because deleting that `ВП` can
    change the previous-command context observed by exponent entry.
    It recognizes ordinary integer or fractional
    digit-runs (`12`, `1.2`), their signed open-entry forms, and normalized
    exponent-entry literals such as
    `5 ВП 3`, `1.2 ВП 3`, `5 ВП 3 /-/`, `5 /-/ ВП 3`, or
    `5 /-/ ВП 3 /-/` once the prior value has been closed by a safe
    X2-affecting sync. Simple repeated literal runs can absorb the same
    side-effect-free empty/address/helper suffix before an explicit X-preserving
    X2 sync or terminal tail; helper bodies that store or otherwise do more than
    gap preservation remain visible. A repeated `literal; pure unary` run, including a chain
    of documented pure unary operators separated by free-standing
    X/stack/X2-preserving empty cells, non-executable address-byte gaps, or
    removable direct/proved-indirect `ПП`/`В/О` helpers whose bodies contain only
    those same side-effect-free gap cells, can
    also collapse to `.` either before
    an explicit X-preserving X2 sync, before `С/П`/end-of-program, before a
    direct jump to a label/orphan-address-only terminal tail, before a backward
    direct numeric jump or proved indirect jump whose numeric target already points
    to such a terminal tail and therefore is not shifted by deleting the repeated run,
    before a conditional branch/loop whose fallthrough and proved target both reach
    terminal tails, with numeric and proved-indirect targets accepted only when
    they are likewise address-stable before the removed run, across a direct or
    proved-indirect transparent `ПП`/`В/О` helper that preserves stack, visible
    `X`, and hidden X2 and whose numeric target is address-stable, or before
    a direct `В/О` return when the return-aware stack guard proves the removed
    entry/lift is not observed by the caller. In those terminal cases the
    expression itself preserves X2, the source is either a decimal digit-run or a
    normalized exponent-entry literal such as `5 ВП 3`, or a documented stable
    constant producer such as `F pi`, the hidden X2 set already contains the
    same stable `expr-key:*`, visible `X` proves the same dot-restore value, and
    the unsafe-shape, stack-lift, and context-sensitive restore guards all
    remain clean. Repeated
    two-operand RPN runs are handled through the same stable key model for
    binary operators when both operand sources are proved; each operand may be
    a proved decimal, exponent-entry, register, indirect-register, or stable
    constant source followed by documented pure unary operators, and the binary
    result may also feed a pure unary tail before an explicit X2 sync or a
    terminal boundary, including a guarded `В/О`, a direct jump to a
    terminal tail, or a backward direct/proved-indirect numeric jump to an address-stable
    terminal tail, when the expression is
    X2-preserving. A more
    general linear RPN parser also builds a small stack of the same stable facts,
    so nested expressions such as `sqrt(2); В↑; sqrt(3); +; В↑; sqrt(4); +; F*`
    can reuse the final hidden X2 value through `.`. For replacements that end
    at an explicit X2 sync, the post-replacement X2/VP/stack exposure guards use
    the shared backward-numeric-flow rule, so address-stable numeric conditionals
    and calls, including proved indirect forms, do not become false barriers.
    Proved indirect targets at or after the removed range remain opaque in this
    deletion-sensitive context. An explicit `В↑`
    may separate operands; the parser can cross documented X/stack/X2-preserving
    empty cells, orphan address-byte gaps, and removable transparent return helpers
    between source, separator, unary, binary tokens, explicit X2 syncs, and
    terminal `С/П`/`В/О` boundaries, and the
    rewrite is refused if deleting
    the repeated run's entry/lift cells can expose a later stack consumer. The
    expression parser can cross documented X/stack/X2-preserving empty cells
    before that explicit sync, while role-bearing `/-/` cells
    are not parsed as replaceable literal sign suffixes. Direct `П->X r` and
    proved stable-indirect `К П->X R7..Re` sources also participate in the
    same stable expression parser, so repeated synced unary or binary runs
    such as `П->X r; F...; F*` or `П->X a; В↑; П->X b; +; F*` can collapse
    to `.` while the normal stack-lift and register-dependency guards prove
    the source registers were not changed. Mutating indirect selectors
    (`R0..R6`) are not accepted as expression sources. When a cell range can
    be read both as a full
    exponent-entry literal and as a mantissa prefix before `ВП`, the pass tries
    the full literal first and then the prefix; the prefix is replaceable only
    when the inserted `.` itself becomes the first X2 restore and recreates the
    same mantissa source for that `ВП`. Fractional digit-runs remain explicit
    before a following `ВП` source context; a repeated normalized non-zero
    integer digit-run, signed digit-run, or normalized exponent-entry literal
    with a non-leading-zero mantissa may also be replaced before an immediate
    `ВП`, or before a free-standing `КНОП`/`К1`/`К2` and `/-/` restore gap
    followed by `ВП`, including when a transparent direct/proved-indirect
    return helper sits between the gap and `ВП`: emulator tests prove that the
    inserted `.` preserves the same mantissa source for that exponent entry.
    Leading-zero and signed-zero forms are excluded from this
    shortcut because their restored mantissa shape is observable, and
    leading-zero exponent mantissas stay explicit for the same reason. The VP
    reachability guard is subroutine-aware: direct/proved-indirect calls carry a
    return stack, so a leading-zero literal before a transparent helper and a
    following `ВП` is still kept explicit. If the
    following code cannot observe that raw mantissa shape, normalized X2 facts
    may still replace leading-zero decimal literals by visible restored value
    (`02 -> .` after X2 holds `2`), but that restored-visible proof is accepted
    only for later `.` exposure, not as a general previous-command proof for
    `/-/` or `ВП`.
    Leading-zero exponent mantissas are normalized after
    that closing sync (`05 ВП 3` -> `5000`, `00 ВП 3` -> `10000`), but active
    exponent-entry X2 remains shape-only because an immediate `.` can still
    signal `ЕГГ0Г`. Exact scientific decimal values with at most eight
    significant digits may still be restored through `.` and then reused as
    numeric `ВП` mantissas (`100000000 ВП 2`, `0.00000001 ВП 2`), but their
    visible shape remains scientific rather than `mantissa:*:decimal`.
    Too-wide exponent forms, display/raw bytes, and later
    context-sensitive `.`/`/-/`/`ВП`
    observations are kept. The same CFG-aware exposure guard is used for the
    inserted dot, so a branch without a reachable preserving-edge restore is no
    longer a blanket blocker. When the only newly exposed context restore is a
    non-`ВП` `.` reached after an executable gap and the replacement dot
    restores the same exact or restored-visible X2 value, the pass treats the
    original literal sync as redundant; `/-/` and reachable `ВП` restores still
    require the stricter value/shape or mantissa-source proof above. Register value-memory can supply the same decimal
    fact after a direct or proved-indirect recall of a previously stored
    literal-shaped decimal.
22. `dead-store-before-commutative` — removes temporary stores that are followed by immediate `recall` + commutative ALU (`+` or `*`) and never read again before the next write of that register.
23. `dead-store-elimination` — removes direct stores, plus stable-indirect stores with proved targets, whose target register is not live after the write in a CFG that follows proved indirect flow targets (`indirect-target=NN`) and does not affect number-entry/input finalization or the previous-command context consumed by `ВП` while it restores X2; mutating indirect selectors are kept. The candidate-searched `exact-stack-dead-store-elimination` phase runs first and handles the narrower store→call→overwrite case hidden by joined-return liveness: a bounded concrete return-stack walk must prove that every path overwrites the register before reading it. This early phase accepts only a wholly symbolic direct-flow CFG and fails closed on numeric operands, orphan address cells, or materialized indirect flow; physical selectors are owned by the separately retargeted and final-CFG-verified finalization transaction.
24. `last-x-reuse` — removes `П->X r` when `X` already contains `r` from the immediately preceding direct/proved-indirect `X->П`, a kept direct/stable recall, X2 decimal register-memory, decimal preload metadata, decimal display-shape memory such as `exponent:*:*:decimal`, or structural hex/super shape-memory proving that current X was rebuilt as the same concrete value/display shape, including exact decimal display-shape versus ordinary decimal-value equality after restored-visible normalization, possibly through documented empty operators `К НОП`/`К 1`/`К 2`, direct conditional fallthroughs, counted-loop `F L0`..`F L3` fallthroughs for non-counter registers, unreferenced compiler marker labels, and transparent direct/proved-indirect return helpers whose bodies are proved to preserve stack, visible X, and X2. Mutating `R0..R6` indirect-call selectors drop only the alias to the mutated selector register, so a later recall of that same selector is still kept. The pass preserves recalls that serve as the last X2 sync before `.`/`/-/`/`ВП` before the next X2-affecting op, including direct `В/О` returns. A stack lift that can reach a downstream consumer through direct or proved-indirect flow also keeps the recall unless a previous producer that this pass keeps already supplied the same visible value in `Y` and the shared scheduler proves the deeper stack difference is dead. Shape-memory proofs do not make decimal exponent, raw decimal mantissa, or structural `.`/`/-/` restores dot-safe; labels targeted by string, numeric, or proved-indirect flow plus procedure starts are entry barriers, and unknown indirect flow makes labels barriers too; mutating indirect stores can seed the X fact because the store remains, while mutating indirect recalls are not removed.
25. `r0-fractional-sentinel` — drops redundant immediate `П->X 3`/`X->П 3`
    after fractional-R0 indirect access when `R0` liveness proves that the
    direct access only repeats the hardware-selected `R3`; it also removes
    later `X->П 0`/`П->X 0` repetitions when the same straight-line path has
    already left the hardware `-99999999` sentinel in `R0` and `X` is proved to
    hold the same value, and rewrites direct `БП 99` / `ПП 99` / `F x?0 99`
    flow to `К БП 0` / `К ПП 0` / `К x?0 0` when `R0` is already proved fractional and the
    resulting sentinel write is dead. A final post-layout verifier can perform
    the same rewrite for label targets only after replacing the two-cell branch
    proves that the label will land exactly at hardware address `99`.
26. `indirect-selector-integer-part` — tracks the proof marker from
    `fractional-indirect-addressing` and removes a redundant `К [x]` after the
    same stable selector register is recalled as an already-truncated integer.
27. `address-code-overlay` — a final post-layout verifier moves labels from a
    single-cell op immediately after `БП target` or a proved-terminal
    `ПП target` onto the branch address byte when removing that op proves the
    address byte will execute as the same opcode. It can also move a separate
    referenced label from a later one-cell entry onto any branch/call/conditional
    address byte, while leaving that branch's ordinary continuation after the
    operand byte, when static control flow proves the old entry had no linear
    fallthrough and removing the old cell cannot shift fixed numeric/formal
    targets. Such a distant executable must itself have no linear continuation:
    either `В/О`, an unconditional `К БП R` carrying a final
    `indirect-target=NN` artifact whose target is before the removed cell and
    therefore does not shift, or a one-cell operation whose old continuation
    and new continuation are both unconditional direct `БП` commands resolving
    to the same target. If the ordinary official address byte does not match, the verifier
    may choose the executable byte as a formal-address alias, but only when that
    formal byte decodes to the same final target label. The overlaid executable
    cell may be an ordinary op or an existing numeric/formal address byte; if the
    overlaid opcode itself takes an address, the following operand byte is kept
    as that command's operand for immediate-continuation overlays. Fixed
    numeric/formal branch operands are rejected when shrinking would move their
    real target. The same verifier can move the branch target label onto the
    branch's own address byte, allowing that operand byte to be the first
    executed opcode. `super-dark-address-code-overlay` additionally tries this
    verified overlay before post-layout indirect-flow selection. It keeps the
    result only when a final super-dark proof succeeds and the composition beats
    flow-only layout, so the address byte may simultaneously be direct-flow data
    and the executable 01..06 continuation of an FA..FF indirect transition.
    The sibling `error-padding-code-overlay` uses the same relocation and
    selector-retarget proof for a different physical dual-use cell: it leaves
    the one cell skipped by resumable `ЕГГ0Г` in place, overlays an independently
    entered `В/О` onto it, and removes only the return's former copy after exact
    final CFG, address, stack/X2, and return-stack equivalence succeeds.
28. `vp-splice` — deletes redundant exponent-entry chains (`ВП ВП`) only
    when the first `ВП` is entered from a proved active number-entry context
    (`active-mantissa`, decimal exponent-entry, or structural exponent-entry);
    a closed-context X2 restore `ВП` can make a following `ВП` observable and
    is not treated as redundant,
    inert empty-op runs before `ВП`, including marker labels and orphan
    address-byte cells between the empty ops and the exponent-entry command,
    adjacent `/-/ /-/`
    exponent-sign toggles, and shape-proved empty separators after at least
    one exponent digit before a non-digit command. It also uses the separate
    VP/exponent context to remove empty separators before `/-/` after
    X2-preserving gaps such as `ВП 3 Fπ КНОП /-/`, and it can remove exponent
    sign toggles after a closed decimal X2-sync-fed `ВП` such as
    `2 F0 ВП /-/ /-/ 3`, or after a store-backed decimal splice such as
    `2 F0 X->П ВП /-/ /-/ 3` / `2 F0 К X->П ВП /-/ /-/ 3`; a non-zero restore run before the proved `ВП`
    (`2 F0 /-/ /-/ ВП 3`, `02 /-/ /-/ ВП 3`,
    `02 /-/ КНОП /-/ ВП 3`) can also collapse when the shared source proof
    shows the same mantissa reaches `ВП`. Structural hex/super preload shapes
    use the same shape-source proof without becoming decimal values. The
    signed-zero forms are kept because `0 /-/ /-/ ВП` still differs from
    `0 ВП`. Active decimal mantissa restore-runs are also compared through the
    shared VP source-key algebra: raw mantissas and their exact display shapes
    can match the source recorded immediately before `ВП`, while signed zero
    stays distinct. When a restore run actually contains `/-/`, the same helper
    may also consult the shared sign-source key algebra: explicit sign-source
    shape keys and non-zero shared decimal/shape sign sources can prove that
    the same source reaches the following `ВП`, while zero-like source keys are
    still rejected so sticky signed-zero mantissas keep their observable source
    change.
    The pass consumes the shared VP shape-context classifier rather than
    decoding local `kind` strings: the classifier records active mantissa,
    active exponent-entry, and closed VP-context phases, decimal vs structural
    source, exponent-digit presence, and the exact splice actions that are
    safe for that state. Restore runs before a proved `ВП` are checked through
    the same helper for decimal active mantissas, active/closed exponent contexts,
    and shape-only structural sources; a mixed `/-/` + empty + `/-/` run may be
    removed when the classifier proves the exponent mantissa/source and exponent
    are identical before the run and before `ВП`, even if an empty op has already
    closed active entry into VP-context. Structural source equality goes through
    the shared shape algebra, so shifted exponent-entry shapes such as
    `hex-exponent:Г:2` can match the equivalent `hex:Г00` source without
    becoming decimal values.
    First-digit splices use that same structural source path, so an immediate
    X2-preserving command before `ВП` can expose a proved pre-command `X` first
    digit plus a hidden decimal/structural X2 tail as the following
    exponent-entry source without adding a special-case rewrite. Decimal tails
    only become structural when the first digit proves a non-decimal display
    shape. The non-empty-command proof is transient: another executable command
    must establish its own source.
    The helper's restore-gap scanner and source-backed `.`-restore admission are
    shared with `x2-noop-restore`, `x2-hidden-temp-restore`,
    `x2-literal-restore`, and the immediate-`ВП` recall-removal proof, so
    those passes use the same
    marker-label/display-sensitive/role safety rules before deciding that a
    `КНОП`/`К1`/`К2`/`/-/` run, including an empty-only run, can be ignored
    before `ВП` or before a proved source restore. The VP-gap wrapper now uses
    the generic terminal scanner's empty-run-terminal mode, so immediate `ВП`
    and non-empty restore gaps return the same structured source/sign proof;
    the empty-run-before-`ВП` planner packages the empty-only removal and the
    optional adjacent duplicate-`ВП` collapse in the same reasoned plan, and the
    proved-`ВП` restore-run planner packages removable indexes, source analysis,
    and refusal reasons instead of leaving each pass to combine the scan
    booleans itself. Fresh-digit and hard-overwrite restore-run decisions
    use the same terminal planner, including closed-plain-context fallbacks for
    fresh digit entry and hard X/X2 overwrite, both with the same
    previous-restore-source guard. Dot-replacement decisions
    before a reachable `ВП` use the same source proof and return explicit
    preservation/blocker reasons, including previous sign-source shielding;
    orphan address-byte cells
    are treated as the same transparent gap elements here as they are inside
    transparent return helpers. The shared admission only
    proves that `.` is available as a restore mechanism; each pass still proves
    the concrete value, visible decimal, or structural source separately. With a
    direct-return context, the same scanner can cross
    direct or proved-indirect `ПП` helper chains whose bodies are only nested
    transparent helper calls and restore-transparent empty/address cells;
    helpers that store, branch, restore X2, recurse, or expose another entry
    remain barriers. The non-zero open/closed mantissa sign-pair
    proof before `ВП` uses the same transparent gap/helper crossing, so it is
    no longer limited to an immediately adjacent `ВП`; mixed shape-only
    structural restore runs (`/-/` plus empty cells before a structural `ВП`
    source) use the same crossing.
    After an X2-preserving gap, a VP-context sign or sign pair is kept when its
    X2 restore is observable (`5 ВП 3 Fπ /-/ С/П`,
    `5 ВП 3 Fπ /-/ /-/ С/П`), but a free-standing `/-/`/empty restore run can
    be dropped before a fresh digit (`5 ВП 3 Fπ /-/ 4`,
    `5 ВП 3 Fπ /-/ КНОП 4`, `5 ВП 3 Fπ /-/ /-/ КНОП 4`), because that digit
    starts new number entry and discards the restored `X`. The same
    previous-executable restore scanner also feeds dot-shielding checks, with
    an explicit mode that skips empty restore cells when the caller needs the
    sign source rather than the nearest restore executable; labels and orphan
    address-byte cells inside the gap are preserved. The fresh-digit proof can cross the same direct or
    proved-indirect `ПП` helper-chain shape when every nested helper reaches
    `В/О` through only restore-transparent empty/address cells, because the helper cannot
    observe the restored `X` and the following digit starts fresh entry. The
    same fresh-digit proof also applies in proved closed plain context: a
    role-free `КНОП`/`К1`/`К2`/`/-/` run after a closing X2 sync is discarded
    before a following digit, but a following `ВП` remains observable and keeps
    the run.
    The
    same kind of restore run is likewise removed before a proved hard X/X2
    overwrite such as `Cx`, including across labels, orphan address-byte cells,
    and that transparent return-helper shape.
    The after-digit separator
    rewrite is deliberately shape-sensitive: the same empty op before the
    first exponent digit, or before another exponent digit, changes number
    entry and is kept. The check now uses the next executable opcode rather
    than the next IR cell, so marker labels or orphan address-byte cells
    between the separator and a following digit keep the separator, while the
    same transparent cells before a real non-digit close command are preserved
    and the separator can still drop.
    Closed-context `/-/ /-/` pairs are removed only when
    value dataflow proves the same sign source in visible `X` and hidden X2:
    an ordinary decimal/register/opaque fact, exact decimal display-shape
    equality such as `exponent:*:*:decimal`, mixed ordinary decimal value versus
    exact display-shape equality in either direction, or structural
    restored-display equality, including synced structural exponent shapes.
    Shape-only proofs cancel the
    pair without decimalizing the shape or making single restores dot-safe. The downstream
    scan still proves the pair is not acting as the previous-command
    shield for a later context-sensitive `.`/`/-/`/`ВП` restore. Register
    value-memory and decimal preload metadata can supply the same proved
    mantissa/exponent context after a direct or proved-indirect recall of a
    previously stored or setup-loaded literal-shaped decimal. The same source
    proof also compares exact decimal display shapes (`exponent:100:0:decimal`
    can match `mantissa:100:decimal`) while keeping leading-zero entry text such
    as `02` distinct from `2`. The same generic `ВП` source proof is also used
    for structural hex/super shapes after direct or proved-indirect return
    continuations and path-sensitive direct-conditional/`F Lx`
    fallthrough X2 syncs; structural arithmetic displays normalized by those
    syncs participate too, while zero-like cases keep the signed-zero guard.
    When such a source reaches `ВП`, the same context
    classifier carries `hex-exponent:*:*` / `super-exponent:*:*` through
    exponent signs/digits, so structural exponent sign pairs can collapse by the
    same rule as decimal exponent sign pairs, still without promoting those
    shapes into decimal value facts. Store-backed `ВП` sources keep a
    separate closed-sign source: `X->П`/`К X->П` followed by `ВП` uses the
    store-spliced hidden mantissa, including transient shape-only structural
    tails such as `FACE -> ACE`; but `X->П`/`К X->П` followed by `/-/ ВП`
    toggles the original hidden decimal or structural mantissa. Only empty
    X2-preserving cells preserve that sign source. Structural hex/super sources
    stay shape-only: the optimizer first prefers the ordinary shared structural
    equality proof, because it also carries stable `expr-key:*` facts. Explicit
    sign-shape metadata is used as a fallback source for both exact decimal
    display-shapes and structural shapes, and never promotes a transient
    store-splice tail into an ordinary `ВП` source.
29. `vp-exponent-splice` — optimization marker emitted to `report.optimizations` when at least one `ВП`/empty-op/sign redundancy optimization pass removes cells.
30. `vp-x2-peephole` — removes redundant `К {x}` that follows a compiler-owned
    `ВП`/X2 marker, display or ordinary, possibly through free-standing
    `КНОП`/`К1`/`К2` empty ops, other role-free X-preserving gaps such as
    `X->П`/`В↑`, unreferenced marker labels, and direct/proved-indirect
    return-helper chains whose bodies also preserve X, and reports
    `vp-fraction-restore` when one or more restores are removed. The removed
    `К {x}` is recognized by opcode rather than by a display/frac comment; the
    preceding `ВП` must carry a boundary marker because a plain opcode pattern
    such as `П->X r; Fπ; ВП` restores X2 but does not generally make `К {x}`
    redundant. The same pass also uses X2 value/shape dataflow to remove a
    role-free, non-display `К {x}` when closed dot-restore value-context `X`
    is proved to be an already-fractional decimal (`0`, `0.x`, or `-0.x`),
    including exact decimal display-shape facts that remain shape-only. It also
    removes role-free, non-display `К [x]` when that closed value context
    already has an exact integer
    display shape, including exact decimal exponent displays whose restored
    value is an integer, exact decimal structural mantissas such as
    `hex:123:mantissa`, and closed structural exponent displays such as
    `hex-exponent:123:1` or `hex-exponent:1.23:2`; value-only integer facts
    are not enough because `К [x]` could otherwise normalize a leading-zero or
    fractional exponent display. Role-free `К |x|` is removed under an exact
    non-negative display proof, including scientific decimal display shapes,
    structural exact-display forms, and decimal-only structural hex/super
    mantissas or closed structural exponents such as `hex:0.123:mantissa` or
    `hex-exponent:1.23:-1`; this ABS-only proof does not make structural shapes
    dot-safe or promote them to ordinary decimal values. Negative values and raw
    display spellings remain observable. This closed value context includes
    proved decimal exponent-entry/`ВП` display contexts when the visible-X
    proof itself is exact; unsafe structural restore contexts remain outside
    the value-context helper. These visible-unary no-op decisions
    are now centralized in the shared X2 value/shape helper, so later passes can
    reuse the same closed-context proof instead of duplicating local
    `К {x}`/`К [x]`/`К |x|`/`К ЗН` rules. Role-free `К ЗН` is removed when the
    same closed-context value/shape proof shows visible `X` is already one of
    `-1`, `0`, or `1`; it uses the shared context-sensitive X2 exposure guard,
    so a following `.`/`/-/`/`ВП` that could observe the removed opcode as
    previous-command context keeps the command explicit.
    Separate value dataflow can still derive the visible results of `К [x]` and
    `К {x}` from exact decimal-only structural displays, but those facts are
    treated as the operation's result, not as proof that the original
    structural X2 value can be restored through `.`.
    These no-op display-shape proofs use the effective visible-X shape view, so
    stable `expr-key:*` computed values that already carry a proved decimal or
    structural display shape participate without requiring a separate explicit
    `xShape` fact. Since `К {x}`, `К [x]`, and `К |x|` preserve hidden X2, these
    no-op proofs do not require hidden X2 to match visible `X`; a later
    context-sensitive `.`, `/-/`, or `ВП` is allowed after a preserving
    executable gap because the restore's previous-command context is unchanged.
    An immediate `ВП` boundary can also remove a proved visible no-op unary
    command when the shared VP source model proves that the command and its
    removal expose the same mantissa source; immediate `.` and unproved
    fractional-source cases remain explicit.
    Negative-integer `К {x}` is handled through the same visible-zero proof, but
    the first signed-zero-producing `К {x}` is kept if a later X2 sync can feed
    a context-sensitive restore; only repeated no-op fractional operations after
    visible zero is already proved may be removed. Immediate restore boundaries
    remain conservative unless a separate VP/source proof covers them.
31. `constant-folding` — deletes identity arithmetic operations (`0+` and `1*`) when both operations are explicit user-facing constants.
32. `bounded-symbolic-superoptimizer` — enumerates short straight-line sequences over `Сx`, `В↑`, `F Вx`, and `X↔Y`, models their complete `X/Y/Z/T/X1` plus hidden decimal-entry `X2` transfer, and replaces a region only when a strictly shorter sequence has exactly the same symbolic state. The replacement must retain the final opcode as well as the state, so the hardware previous-command context is unchanged. The search is bounded to four source cells and three replacement cells, rejects raw/manual/display-sensitive or proof-role-bearing operations, never crosses a procedure boundary, and fails closed before digits, decimal point, sign, or `ВП`. This is opcode-semantics enumeration rather than recognition of source functions, formulas, or examples.
33. `duplicate-failure-tail-merge` — removes duplicated failure tails by redirecting one tail label to an equivalent kept tail; this covers both `(label -> 0 -> pause)` and `(label -> pause -> same terminal flow)` forms, including separated pause-only tails when the removed tail has no fallthrough predecessor.
34. `cse-display-block` — detects identical `recall/plain/.../return(stop)` blocks and replaces duplicates with one canonical block plus jump.
35. `dead-code-after-halt` — removes unreachable IR ops by CFG reachability from entry.
36. `register-coalesce` — merges non-overlapping register live ranges and, when enabled, performs copy coalescing for safe `recall/store` aliases.
37. `arithmetic-if-pass` — merges two branch paths that lower to byte-identical pure linear blocks (same side effects and same single-pass behavior).

A fixed-point loop repeats while transformations continue, up to internal iteration limits.

### Joint constant, mask and continuation placement

For finite display transitions, schedule the opening before assigning
immutable operands. A table word may simultaneously supply an exact
arithmetic constant, an aligned mantissa and a stable indirect destination.
Check the full word for every consumer, including the second digit of a
two-digit address. Cursors and mutating selectors are not scalar homes.
Retain an unpacked alternative and price the resolved main and checked setup.

With `--allow-ms` on stock hardware, also fit a positive integer operand
against all opening rows, independently of affine decomposition. The
phase-bound load at 00..02 delivers U above one verified input. Use ordinary
arithmetic thereafter, not displaced multiplication or division. A separate
certificate allows the fused affine subtraction. Never select timed startup
on a tie. See [the Ms startup contract](ms-affine.md).

### Hardware representation alternatives

See [hardware representations](27-hardware-representations.md) for the sign-carrier
closure, T broadcast, signed FL, monotone guard and optional repeated Ms and
exponent-selected entry protocols. The reciprocal entry uses the PC side effect,
not the displayed return digits as an ordinary number.

### Finite-domain arithmetic after layout

`finite-domain-arithmetic` runs once on the completed stock MK-61 listing.
It searches straight-line windows of two to eight cells. It does not infer a
domain from a variable name, example, sampled run or the endpoints of a
fractional interval. The return-context range proof supplies a complete
enclosure of at most 16 integers. An uninterrupted exact image of such a set
can admit fractions. A recall is an operand only when every incoming context
proves the same ordinary point value in that physical register.

Breadth-first enumeration tries shorter sequences of single digits, enter,
proved recalls, addition, subtraction, multiplication, division, square,
absolute value, sign, reciprocal, integer and fractional parts. For windows
longer than four cells it tries only unary operations and enter, at most
four instructions in total. A unique conditional fallthrough can filter an
integer domain, even when the excluded value is inside its interval. A
second incoming edge or external entry prevents this refinement.

The scalar evaluator uses exact decimal helpers. If the reciprocal of an
integer with magnitude 2 through 9999 is inexact, its sign and strict unit
bound still hold after BCD rounding. Track that open interval through
absolute value and fractional part; sign and integer part give exact points.
Never equate two live intervals, including in last-X, or evaluate an
unsupported operation on them. A possible zero divisor rejects the sequence.
Distinct incoming stack words stay symbolic;
the memo is local to the domain and register environment. The stack, previous
X, entry mode and X2 must agree or be overwritten before observation.
For example, doubling and sign coincide on {-0.5, 0, 0.5}, not on 0.25.
Even the first domain is insufficient if T or hidden state remains live.

The optimizer enumerates independent reductions before publishing any of them.
A bounded weighted interval search maximizes the total saving without counting
overlapping cells twice. If a composition fails, try alternatives that exclude
one of its edits. Recheck every outstanding stack difference on the delivered
graph: a later replacement must not erase the overwrite required by an earlier
one. The normal materializer and final proof gate still decide publication.

Liveness is a backward fixed point over labelled edges and matched return
contexts. A difference must disappear on every continuation before a read,
trap, external interaction or exit. A cycle without a proved overwrite is not
a kill. Binary consumers may use a bounded Cartesian product of certified
ordinary integer Y values with the X domain, never an assumed correlation.

Compare the contracted control graphs including external entries and return
frames. Interior entries, raw/manual operations, unknown control targets and
noncanonical counters remain barriers. Typed indirect control is allowed only
with unchanged physical targets. Executable operands are analyzed as actual
bytes and their position and byte must be preserved. A missing indirect read
or write alias set conservatively covers all 15 stock homes in the proof and
candidate, not in the original. Scalar enumeration has a deterministic budget
of 100,000 steps. Only complete, independently validated proposals can survive
exhaustion.

Price the proposal after address resolution and final proof. A successful
candidate must reduce the main listing without changing the setup or preloads.
The candidate report records the saving or rejection. This pass is outside
the register permutation loop and never consumes the ordinary search budget.

## 14) Setup-program and preload strategy

Setup generation is separate from main program layout when needed:

- `generated-setup-program` indicates that a setup routine was emitted.
- `preloaded-constant` and `constant-synthesis` entries describe synthetic constants.
- `duplicate-preload-store-reuse` — setup preload planning computed one numeric literal once and emitted `X->П` into multiple registers when values were identical in the same preload action.
- `duplicate-preload-register-elision` — when two setup preload entries resolve to the same executable numeric value and the same physical register (for example a literal and an address-form alias), the preload planner still counts both entries as covered but emits only one `X->П r` store.
- `intent-state-lowering` — moves declared state initialization into generated setup by emitting setup `store` operations and records that state-related initialization was lowered out of the main path.
- `auto-preload-initial-state` and `intent-state-lowering` can push selected state to setup only.
- `raw-block-contract` — records and applies the input/output/clobber/preserve contract for raw `core` blocks in helper emission.
- `intent-read-lowering`, `show-read-*` may force setup when runtime behavior or literals require state initialization.
- Setup helpers are themselves subject to the same optimization pipeline (`setup-...` names appear as prefixed entries).
- `indexed-bank-loop` — initializes runs of consecutively allocated indexed bank fields with one compact setup loop when their initializers and register layout allow it.

## 15) Machine features this optimizer may activate in report

Feature flags are added only after successful candidate/optimization evidence:

- `return-empty-stack-jump` — added when `return-zero-jump` is used; means the compiler selected `В/О` as the one-cell `БП 01` shape.
- `branch-removal` — added when `branch-removal` optimization rewrites a branch to a branchless equivalent.
- `indirect-flow` — added when register-held or preloaded indirect flow rewrites (`stable-indirect-flow`, `preloaded-indirect-flow`, `return-trampoline`, `preloaded-super-dark-flow`) are emitted.
- `indirect-memory` — added when indirect-memory selectors are used (`indirect-memory-table`, `indirect-memory-alias-selector`, `indexed-packed-row-table`).
- `dark-entries` — added from cyclic formal dark-entry selection and related layout features.
- `address-constants` — added when constants are reused as arithmetic/address-like data.
- `x2-register` — added when X2/Xп/дисплей-byte scheduling relies on X2 boundaries across display-byte or ordinary hidden-temp paths; opcode metadata follows the reference distinction between X2-preserving, X2-syncing/normalizing, and X2-restoring commands, plus branch-specific effects for direct conditionals.
- `fl-decrement-branch` — added when compact decrement/control forms are selected through optimizer-safe flow patterns (`fl-decrement-zero-branch`, `fl-dead-flag-branch`, `indirect-incdec-counter`, `indirect-underflow-decrement`, `r0-indirect-counter`).
- `stack-resident-temps` — added when any stack-temporary residency optimization is used (`stack-resident-temps`, `stack-resident-indexed-temp`, or `stack-resident-control-flow`); recall-removal proofs use the shared opcode stack-effect profile to avoid deleting `П->X` lifts that can still be observed downstream.
- `negative-zero-degree` — added when `negative-zero-threshold-selector` proof uses the `1|-00` preload trick.
- `x2-restore-boundaries` — added when `vp-fraction-restore` is active.
- `z-stack-register` — added when `z-stack-derived-value-reuse` uses deeper stack-derived storage.
- `display-bytes` — added when display-byte or packed hex-mantissa lowering is active.
- `raw-display-5f` — added when the optimizer emits raw-display opcode `5F` as a display-state mutation.
- `r0-fractional-sentinel` — added when fractional indirect addressing or R0 fractional sentinel flow/path is active.
- `r0-t-alias` — added when `r0-indirect-counter` path is selected and R0-transforming aliases are proven safe.
- `error-stops` — added for domain-error stop/trap lowering (`error-stop`, `screen-error-literal-lowering`, `domain-error-guard`). Explicit error opcodes resume at `addr + 2`, so nonterminal uses must account for the skipped cell.
- `code-data-overlay` — added when layout marks address cells as overlayable with code/data reuse.
- `super-dark-dispatch` — added when `super-dark-dispatch` or `preloaded-super-dark-flow` candidate is selected and FA..FF routing is proven.
- `rf-register` — added when the selected feature profile enables direct `Rf` access through `4F`/`6F`.
- `expanded-program-space` — added when the selected feature profile uses 112 official program cells, with `A5`..`B1` as physical cells 105..111.

These are not independent optimizations; they gate whether the lowering strategy can legally use the corresponding opcode/behavior.

## 15a) Exact-machine profile and emulator facts

- `report.machine` — fixed to `mk61` for this toolchain.
- `featureProfile` / `report.featureProfile` — the selected machine feature
  profile id (`mk61` or `mk61s-mini-expand`) in JSON output. `mk61` is the
  default profile and may be omitted in source.
- `report.machineFeaturesUsed` — feature names set from successful candidate/evidence, as listed above.
- Feature-profile entries such as `rf-register` and `expanded-program-space`
  are added when the source declares `feature mk61s-mini-expand` or when the
  same profile is forced with `--feature mk61s-mini-expand`.
- Under `mk61s-mini-expand`, compiler-owned scratch and constant-preload
  register allocation may use `Rf`; for example, optimizer constant preloads
  can select `Rf` and recall them through `6F`.
- The profile changes only the modeled machine resources below:

| Resource | `mk61` | `mk61s-mini-expand` |
| --- | --- | --- |
| Direct data registers | `R0`..`Re` | `R0`..`Rf` |
| Official program cells | 105, `00`..`A4` | 112, `00`..`B1` |
| First compiler-visible dark/side formal address | `A5` | `B2` |
| Visible stack | `X/Y/Z/T` | unchanged |
| Subroutine return stack | 5 levels | unchanged |
| X2/display-side register | present but not addressable | unchanged |

- `4F` and `6F` are interpreted as direct `Rf` store/recall only under
  `mk61s-mini-expand`. In the default `mk61` profile, symbolic direct `Rf` raw access
  is rejected and raw `4F`/`6F` stay stock low-level bytes/R0-alias behavior.
  Symbolic indirect `К ... f` forms remain invalid; indirect `*F` raw bytes stay
  stock R0 aliases.
- The debug `program_behavior_digest` harness uses the stock `mkpro::emulator::MK61`
  model. It reports `mk61s-mini-expand` as unsupported instead of running an
  expanded-profile program through the stock 105-cell/R0-alias emulator.
- `report.emulatorFacts` — static probe-backed machine truths used by lowering and verified
  rewrites. They are report/profile facts, not a runtime emulator oracle and not an
  optimizer candidate-acceptance gate; risky candidates still need local proof obligations.

- `undocumented-opcodes` (feature precondition) — source-level pass uses `F0..FF` and undocumented aliases only where exact behavior is proved safe.
- `extra-cells` (feature precondition) — non-official/extra physical cells are tracked via
  `report.budgetReport.extraCells` and included in `report.budgetReport.totalPhysicalCells`.

Profile facts in `report.emulatorFacts`:
- `return-empty-stack-jumps-to-01` (`status: proved`) — `В/О` with an empty return stack behaves as one-cell `БП 01` during continuous execution.
- `zggog-return-stack-preload` (`status: probed`) — a normalized `ЗГГОГ` with exponent `200..299` sets PC `20..29`, loads five stored return addresses from the exponent suffix and four mantissa byte pairs, and then exposes a deterministic sixth dirty target.
- `long-monster-return-stack-display` (`status: probed`) — `F 1/x` applied to a `ЗГГОГ` exposes the ten return-stack digits as a long monster; this is used as an observation oracle only.
- `uniform-dirty-return-stack-restores-after-call` (`status: probed`) — after exhaustion leaves five equal stored addresses, a balanced leaf call restores the uniform stack and a later `В/О` selects the same dirty target.
- `r0-star-f-aliases` (`status: proved`) — `*F` aliases track as matching `*0` entries with explicit `R0` transformation; neither form preserves `R0`.
- `super-dark-fa-ff-indirect` (`status: proved`) — `К БП R` with `R = FA..FF` executes one command at `48..53`, then continues at `01..06`.
- `fa-direct-vs-indirect` (`status: proved`) — direct `БП FA` consumes/overwrites the next operand byte, while indirect `К БП R` leaves `01..06` bytes available as continuation space.
- `r0-fractional-jump-99` (`status: proved`) — `К БП 0` with `0 < R0 < 1` jumps to `99` and leaves `R0 = -99999999`.
- `r0-fractional-selects-r3` (`status: proved`) — `К П→X 0` and `К X→П 0` with `0 < R0 < 1` can select `R3` and leave `R0 = -99999999`.
- `negative-zero-degree-threshold` (`status: proved`) — with `1|-00` in `Y`, multiplying by `X` then normalizing through `В↑` produces a binary threshold at `|X| = 1`.
- `step-vs-run-delta` (`status: proved`) — continuous-run behavior is the default and step-only deviations are explicitly modeled through `mk61` facts and verification.

## 16) Proof-guided safety model (important)

The optimizer does not blindly apply undocumented behavior. Several proofs are explicitly logged and checked:

- `value-ranges`, `observability`, and `formal-address-operands` when source bounds are known.
- `branch-equivalence` — records that conditional rewriting (`branch-removal` and arithmetic-if-family rewrites) was proven equivalent for the rewritten branch shapes.
- `negative-zero-threshold-selector` proof for threshold selectors.
- `indirect-addressing-ranges` proof when selector stability is required.
- `indirect-memory-alias-selector` proof when indexed-bank lowering depends on non-linear two-digit memory aliases, including negative selector values.
- `display-byte-observable-boundary` proof for display-byte candidates when only display-observable boundaries allow the optimization.
- `super-dark-suffix-layout` proof when FA..FF dispatch is selected.
- `return-stack-empty` proof for `I/O` as `JP 01` behavior.
- `zggog-return-stack-script` proof when two to six uniquely entered terminal jumps and an optional dirty-target self-loop are replaced by `В/О`; it includes post-layout target encoding, the exact sixth-and-later dirty-target formula when used, relocation-safe alignment padding, a terminating one-shot chain or exact stable dirty self-loop, and strict final-size reduction.

If proofs are insufficient, those transformations are not activated.

## 17) Practical tuning rules for game authors

1. Prefer stable finite ranges for counters and coordinates.
2. Keep branch conditions simple and deterministic.
3. Compose displays from a few reusable fields.
4. Reuse identifiers in temporary values; this helps current-X reuse.
5. Avoid unnecessary string temporaries; prefer direct `pause(...)` fragments.
6. Keep helper-like repeated computations in one place to trigger CSE and helper lowering.
7. Use single-purpose states and avoid side-effecting function wrappers unless semantically necessary.

## 18) What to inspect first after a compile

1. `report.budgetReport` for fit and largest blocks.
2. `report.optimizer` to see which capabilities were `active` / `considered` / `planned`.
3. `report.optimizations` for concrete names.
4. `machineFeaturesUsed` to ensure edge tactics were only enabled where intended.
5. `proofs` to validate any risky-looking branchless and indirect behavior.

## 19) Non-goals and current limits

- The compiler does not expose every microcode trick as a source hint.
- Some capability entries remain `candidate`/`planned` while not yet stable enough for global enabling.
- Optimization priority is always bounded by semantic safety and layout validity, then by cell budget.

### Deferred better-than-TS candidates (deferral policy lifted)

**Policy update.** TypeScript parity is no longer a constraint. The native C++
compiler is now the source of truth and is allowed (encouraged) to produce
shorter programs than the TypeScript reference. The committed oracle files under
`native/oracles/examples/` are re-anchored to native output, not TS output.

**Re-anchor pipeline.** The native oracle contract tests support a bless/update
mode gated by the `MKPRO_NATIVE_BLESS` environment variable. When
`MKPRO_NATIVE_BLESS=1` is set, `golden_listing_contract_matches_typescript_contract`
rewrites the committed oracle artifacts (`listing.txt`, `hex.txt`, `setup.txt`,
`variants.txt`, plus the cheap space-joined `bytes.txt`) from the current native
output instead of asserting equality. `keys.txt` has no native formatter and is
left untouched (it is existence-checked, not content-checked). The mode is a
no-op when the variable is unset. Workflow: build, run the suite once with
`MKPRO_NATIVE_BLESS=1` to regenerate, then run normally to confirm green.

Each candidate below records the affected program/fixture, the lowering variant,
the measured before→after sizes, the mechanism, and its current status now that
the deferral policy is lifted.

#### Applied post-parity optimizations

- **(#1, DEFECT 4) Aggressive post-layout indirect-flow rescue enabled by default
  for every program + static-proof selection gate.** *Applied.*
  `allow_aggressive_post_layout` in `native/src/core/compiler.cpp` is now `true`
  for all programs (it only honors an explicit `disable_aggressive_post_layout`
  opt-out used by focused unit tests). Two correctness guards make the smaller
  forms safe to ship:

  1. **Helper-overlay preload retargeting (the DEFECT-4 fix).**
     `optimize_post_layout_address_code_overlay` in
     `native/src/core/post_layout_indirect_flow.cpp` deletes/overlays a code cell
     to pack a multi-entry helper, which shifts every following address by one.
     Previously it rewrote the in-stream operands (`БП 6D`, `К ПП 7`, …) but
     **not** the externally preloaded indirect-flow selectors, so a preloaded
     loop-back/return selector (e.g. `R7 = 72`) kept pointing at the pre-shift
     address and the program jumped one cell off. On the `BitClear` fixture this
     read a cleared-but-present cell as `0` instead of `1`
     (`{set 7, clear 3, query 7}`). The pass now returns an
     `AddressCodeOverlayApplication` describing the removed/overlaid cell and
     `retarget_selector_preloads_after_overlay` rewrites the affected preload
     values (and their listing comments) to the post-shift target. `BitClear`
     now answers `1`; `emulator_bitmask_facts` is green with the rescue on.
  2. **Static proof acceptance gate.** Candidate selection ranks purely by cell
     count, so a smaller-but-miscompiled candidate could otherwise win.
     `candidate_needs_static_proof_gate` marks the risky families
     (`aggressive_post_layout_indirect_flow`,
     `dual_use_constant_indirect_flow`, `runtime_indirect_call_flow`,
     `preloaded_indirect_flow`, forward indirect flow, dead-integer fractional
     selector elision, fractional selector packing/forced preloading,
     synthesized dispatch);
     `optimizer_static_gate_accepts` accepts them only when the final candidate
     artifact passes the local verifier for that optimization boundary
     (`indirect-flow-targets`, `runtime-indirect-call-targets`,
     `fractional-selector-data-values`, `suppressed-constant-preloads`,
     `computed-dispatch-targets`). The same verifier results are published in
     `ProofReport`; the report is not the source of acceptance. The
     emulator-backed `program_behavior_digest` remains available for
     CLI/debug/regression checks, but is not load-bearing in optimizer candidate
     acceptance.

  Historical measurements included `basic` 8→7, `functions-demo` 25→16
  and `tiny-game` 27→23. The former `human` 27→23 shortcut was subsequently
  invalidated and removed: it depended on a program name and did not preserve
  arbitrary function bodies or the complete machine-state contract.
  `emulator_indirect_flow_equivalence_matches_typescript_contract` now checks
  renamed and varied source programs against ordinary lowering, including
  stack and X2 observations. Current sizes are recorded in the size baselines,
  not these historical measurements. The gate also
  **caught a previously-shipped miscompile**: the
  committed `fox-hunt-mk61` aggressive form (60 cells) returned
  `--01-- 1,` where the trusted baseline returns `--01-- 2,` on the first input,
  so the gate rejects it and the program settles on the correct 65-cell form
  (60→65 is the only oracle that grew, and it replaces incorrect output). No
  other example's oracle changed.

- **(#5) Hoisted-helper coord-list one-cell indirect loop-back.** *Applied.*
  `emit_known_one_indirect_loop_back` in `native/src/core/compiler.cpp` previously
  refused to emit the one-cell indirect `К БП R` loop-back whenever
  `hoist_shared_helpers` was set, forcing the explicit two-cell `БП 00` direct
  branch to match the TypeScript test-only variants. The parity gate was removed;
  the rewrite is still guarded by its real correctness preconditions
  (`coord_list_counter_known_one` is proven and the loop target actually lives at
  address `00`, i.e. `zero_address_labels.contains(target)`), so a leading hoist
  jump that shifts the body off `00` keeps the explicit branch. Measured: the
  `fox-hunt-mk61` hoisted variants (`hoistSharedHelpers`,
  `hoistSharedHelpers+hoistProcs`, `shareRandomCell+hoistSharedHelpers`,
  `hoistSharedHelpers+canonicalizeIfChains+tailBranchInversion`,
  `guardedPrologueGadgets+hoistSharedHelpers+hoistProcs`,
  `sharedBitMaskHelperCalls+hoistSharedHelpers`) drop **66 → 65 cells** (trailing
  `… 07 50 51 00` → `… 07 50 82`). No default (candidate-search) output changed
  and no other example's oracle changed; all emulator/behavioral tests stay green.

- **(#6) Runtime indirect-call flow for non-hoisted test-only variants.**
  *Parity gate lifted (currently inert on committed examples).* The
  `runtime_indirect_call_flow` pass in
  `native/src/core/passes/preloaded_indirect_flow.cpp` previously skipped
  non-hoisted, non-explicit `disable_candidate_search` variants so their
  fingerprints kept the TypeScript direct-call form. The pass already runs (and is
  exercised by regression tests) in the default candidate-search pipeline; the parity
  skip was removed. On the current example corpus this produces no fingerprint
  change: native's `runtime_indirect_call_plans` finds no plans for the
  non-hoisted primary variants (e.g. `rambo-iii` primary stays at 129 cells even
  with `runtime_indirect_call_flow` forced on), so the documented `rambo-iii`
  shrink is not reproduced by lifting the gate alone — it requires plan-generation
  work, not just removing the suppression.

- **(#1, DEFECT 3) Raw-load-stable dark selectors for post-layout indirect flow.**
  *Applied.* `selector_for_target` in both
  `native/src/core/passes/preloaded_indirect_flow.cpp` and
  `native/src/core/post_layout_indirect_flow.cpp` emitted a dark formal alias
  (`formal_label_from_ordinal`) for *every* indirect-flow target. Those aliases
  decode to the right address inside the calculator, but they are delivered to the
  runtime/test harness as a **raw register preload**, and only the B/C/D-prefixed
  aliases (targets `0..27`) survive that raw load. An E-prefixed alias
  (`"E0".."E9"`, targets `28..37`) parses as exponent notation and throws, and an
  F-prefixed alias (`"F0".."F9"`, targets `38..47`) has leading BCD nibble 15 that
  normalizes away (e.g. `"F6" → 6`), so the delivered selector jumped to the wrong
  address. The fix keeps the dark alias only for targets `0..27` and falls back to
  the raw-stable plain decimal address for `28..47`. This is a pure correctness
  fix at **zero size cost**: it re-blesses 11 examples (selector-value changes in
  setup/listing only — `alaram`, `cave-treasure`, `dangerous-loading`,
  `fox-hunt-mk61`, `game-100-pig`, `giants-country`, `minesweeper-9x7`,
  `minesweeper-9x9`, `teleport`, `tic-tac-toe`, `treasure-hunter-2`) with **every
  `hex`/`bytes` step count unchanged (delta 0)**. After this fix the
  `BitMembership` fixture in `emulator_bitmask_facts` is correct
  (`bit_has → 1`), confirming the earlier `R e = F2` "live-register clobber"
  symptom was in fact this raw-load degradation, not a liveness bug (register `e`
  is only used as a selector scratch in that program, never recalled as data).

- **(#2) Position-independent `BEEr NN` two-digit text-display helper.**
  *Applied (correctness only; no size win on any selectable form).*
  `emit_two_digit_text_display` in `native/src/core/compiler.cpp` emits a
  self-contained digit-renderer subroutine whose two internal targets — the `ПП`
  call to the renderer entry and the renderer's own `F x<0` sign branch — were
  hard-coded as the absolute addresses `34` and `45`, correct only when the body
  starts at address `00`. `lower_text_display_statement` therefore bailed in two
  ways: a `current_machine_address(context) != 0` guard (would have emitted wrong
  absolute targets off address `00`) **and** an outright
  `hoist_shared_helpers || hoist_procs` early return (so hoisted-helper variants
  fell through to the generic display path and *threw* `… display literal "BEEr "
  that is not lowerable yet`). The fix relocates the two targets by the body's
  actual base address: `base = current_machine_address(context)` (the count of
  non-label cells already emitted, i.e. the prologue length), then emits
  `ПП (base + 34)` / `F x<0 (base + 45)`. At `base == 0` this reproduces the
  original `ПП 34` / `F x<0 45` **byte-for-byte**, so every selectable default is
  unchanged; off `00` the targets follow the body. (Relocating via post-layout
  *labels* instead was rejected: it let the `return_suffix_gadget` IR pass fire on
  the now-label-bearing renderer tail and cascade into a different default form,
  which is out of scope here.) Both the address-`0` guard and the hoist early
  return are removed; the lowering is still narrowly fenced (literal prefix is
  exactly `"BEEr "`, two-digit `0..99` source in `R0`, fixed scratch registers
  free). Emulator-verified: the `primary`, `hoistSharedHelpers`,
  `hoistSharedHelpers+hoistProcs`, and default (candidate-search, behavioral-gate
  on) compiles of `99-bottles` are all byte-identical (52 cells) and produce an
  identical `mkpro::emulator::MK61` display transcript to the committed 52-cell
  reference across `bottles ∈ {0,1,7,13,42,80,99}`; the default compile reports
  `screen-text-lowering` and is accepted by the optimizer selection pipeline.
  Measured oracle
  change: **only `99-bottles/variants.txt`** — the six hoisted variants
  (`hoistSharedHelpers`, `hoistSharedHelpers+hoistProcs`,
  `shareRandomCell+hoistSharedHelpers`,
  `hoistSharedHelpers+canonicalizeIfChains+tailBranchInversion`,
  `guardedPrologueGadgets+hoistSharedHelpers+hoistProcs`,
  `sharedBitMaskHelperCalls+hoistSharedHelpers`) move from `throws …` to
  `steps=52 | …`, byte-identical to `primary`. For `99-bottles` the hoisted body
  still lands at address `00` (it has no other helpers to hoist), so the relocated
  targets equal the originals — there is **no cell-count win on any selectable
  form**; the change purely makes the previously-failing hoisted variants compile
  correctly (and makes the helper correct at any base for future programs that do
  shift it). `hex`/`bytes`/`listing`/`setup` for `99-bottles` are unchanged
  (delta 0) and no other example's oracle changed; full `ctest` stays green.

#### Candidate status after the DEFECT-4 fix + static proof gate

Candidate **#1** is now **Applied** (see "Applied post-parity optimizations"
above): the helper-overlay packing was repaired and the static proof selection
gate makes the whole class of "smaller-but-wrong" unproved forms unselectable.
The remaining candidates below are now *mechanically unblocked* (they ride the
same now-correct, gated rescue). On the committed example corpus #3 and #4
produce no further shrink, and #2 has since been resolved on its own
(position-independent relocation, now Applied above):

- **(#3) Reference-size post-layout indirect-flow rescue (e.g. `Dungeon`
  primary).** *Unblocked, no corpus shrink.* This rides the same post-layout
  rescue fixed under #1, so it is now correct and statically proof-gated rather than
  "likely-incorrect". With the rescue enabled by default the candidate is tried
  and validated for every program, but on the current corpus no smaller
  statically-proved form is found/selected for `Dungeon` (stays 75) — the
  gate reports no rejected aggressive candidate, i.e. the packed form is not
  strictly smaller here. No oracle changes; nothing grows.

- **(#4) `fox-hunt-100` post-layout forward-call selector packing.** *Unblocked,
  no corpus shrink; historic target already beaten.* The mechanism is the
  now-correct, gated rescue from #1. `fox-hunt-100` already compiles to **103**
  cells under the corrected engine (well below the old 122-cell target the
  variant aimed at), and no strictly-smaller statically-proved form is
  selected on top of that, so its oracle is unchanged.

- **(#2) `BEEr NN` text-display lowering in hoisted-helper variants.** *Resolved
  — now Applied (see "Applied post-parity optimizations" above).* The two-digit
  text helper is position-independent: `emit_two_digit_text_display` relocates its
  internal `ПП`/`F x<0` targets by the body's actual base address
  (`current_machine_address`), so the form is correct at any address. Both the
  `current_machine_address(context) != 0` guard and the
  `hoist_shared_helpers || hoist_procs` early return were removed; the only oracle
  change is `99-bottles/variants.txt` (six hoisted variants move from `throws …`
  to a 52-cell fingerprint byte-identical to `primary`). There is no cell-count
  win on any selectable form — it purely makes the latent hoisted variants
  correct.

This reference should be used as a working map while reading generated listings in explain/json mode: every named optimization corresponds to a concrete rewrite class that can be correlated with local sequences in emitted IR or final machine text.

## Dead-integer fractional selectors (address synthesis on data registers)

A fractional data constant `C` (0 < C < 1) preloaded into a register can double
as an indirect jump/call address by retuning the register's integer part to a
target address `T`, so the register holds `T.C`. The integer part `T` is what
the calculator's address resolution consumes, while the fractional part `C` is
the data. The candidate plans are discovered from the **actual post-layout
listing** (`direct_flow_target_stats`), so the target tracks where each helper
body really landed rather than a fixed guess; forward-sitting helpers are
eligible too (`fractional-constant-selector-forward`).

Normally reusing such a register on the data side costs a `К {x}` recovery op to
strip the integer part. The `assume_dead_selector_integer_part` mode
(`-dead-int` candidate twins) elides that recovery — sound **only** when every
data read of the constant is insensitive to the integer part. This is exactly
the density trick used by hand-written reference programs (one register serving
as both data and address with no recovery tax).

The native optimizer treats `-dead-int` as a dangerous proof-gated form: it is
generated only as a last-ditch candidate and enters the static proof gate via
`assume_dead_selector_integer_part`. Accepted local proofs are final-artifact
shapes where the retuned selector is either immediately erased
(`recall retuned selector; К {x}`) or forwarded through a direct register store
whose live X value is immediately erased and whose later direct recalls are also
immediately followed by `К {x}` before any overwrite. Stored selectors may be
used as address/control selectors only when that final indirect step carries the
same `indirect-target` proof artifact that the indirect-flow verifier checks;
when a store forwards the still-live retuned X directly into an unconditional
`К БП R`, every proved path from the jump target must reach `К {x}` before that
X value is observed; documented empty operations `К НОП`/`К 1`/`К 2` and
proved unconditional jump links are transparent to this check;
stored or direct selectors may also feed proved indirect-memory recalls when
the final step's `indirect-memory-targets` marker contains the memory register
selected by the retuned carrier value. Unmarked or mismatched indirect uses
remain rejected. Other dead-integer candidates, including arithmetic uses such
as `recall; *`, indirect memory stores that would write the selector as data, or
stored recalls consumed before `К {x}`, remain rejected until their own local
dead-component proof exists. The emulator is not used to bless this candidate.

## Emulator decoupling

Optimizer candidate acceptance is static-proof gated. Any new optimizer option that changes control flow, selector meaning, delivered preloads, or data/control dual use must be added to the static proof-gate predicate together with a local verifier, or remain unselectable by automatic candidate search. The MK-61 emulator is not
load-bearing in the candidate-selection path: `program_behavior_digest` and the
equivalence scenarios remain for CLI/debug/regression checks, while dangerous
optimizer candidates must satisfy local proof obligations at the boundary of the
specific rewrite.

The build graph enforces the same boundary: `mkpro_core` contains the production
compiler and optimizer, while the emulator-backed behavior digest and emulator
sources live in the separate `mkpro_debug` target used by CLI/debug/regression
surfaces.

This gate covers automatic optimizer candidate ranking and selection. Explicitly
forced compile options remain an expert/debug surface: they can still request a
rewrite directly, but the optimizer will not select an unproved dangerous
candidate on its own.

Current code anchors:

- `candidate_needs_static_proof_gate` identifies candidate families that are not
  safe to rank by size alone.
- `optimizer_static_gate_accepts` accepts only candidates whose final emitted
  artifact passes the relevant local proof verifier; `ProofReport` mirrors that
  result for public reporting.
- `address_formula_matches_constraints` re-checks synthesized dispatch formulas
  without running the emulator.

Current local proof obligations:

- `computed-dispatch-targets`: every saved dispatch constraint must be reproduced
  by the saved formula through the static address resolver, and each solved plan
  must have a matching final `К БП r` artifact whose comment starts with
  `computed dispatch;`, has a non-empty
  `computed-dispatch-targets=...` marker for the same stable selector register
  and a `computed-dispatch-proof-targets=...` marker whose numeric targets match
  the saved proof constraints.
- `indirect-flow-targets`: every annotated preloaded indirect branch/call must
  use a stable selector register, have a matching final selector value for that
  register, and that value must statically resolve to the annotated target.
  Annotated targets outside the selected profile's official MK-61 program
  address range (`0..104` for `mk61`, `0..111` for
  `mk61s-mini-expand`) are not proof artifacts.
- `runtime-indirect-call-targets`: runtime indirect-call rewrites, including
  aggressive threshold variants, must enter the target literal digits immediately
  before the selector store, store into the same stable register used by the
  annotated indirect call, and avoid any later store that overwrites that
  register first. The annotated target must be in the selected profile's
  official MK-61 program address range (`0..104` for `mk61`, `0..111` for
  `mk61s-mini-expand`).
- `fractional-selector-data-values`: selector reuse and forced fractional selector
  preloads must prove every required selector value individually. Each value must
  either be recovered with a proof marker attached to the `К {x}` recovery opcode
  or match a natural value in the final preload table for a stable indirect
  selector register that already preserves the fractional data. A copied comment
  on any other opcode is not a proof.
- `suppressed-constant-preloads`: each suppressed preload value must be absent
  from the final preload table. This is a standalone proof gate for suppress-only
  candidates and a sub-obligation for mixed indirect-flow candidates.
The `indirect-target=...`, `preloaded Rn=...`, `runtime indirect call selector
...`, and `runtime indirect call; ...` comments emitted by these rewrites are
proof-carrying metadata. They must be preserved by later layout/reporting passes:
the static gate parses them to connect the final emitted opcode, the final delivered
selector value, and the local proof obligation. They are not merely listing
decoration.

The marker format is intentionally strict. Runtime markers must appear as the
comment prefix, numeric marker fields must end at a field boundary, and formal
selector aliases are compared as aliases rather than normalized as numbers.
For preloaded indirect flow, `preloaded Rn=...` and `indirect-target=...` must
appear in that order in the same comment. Malformed, reordered, or embedded
marker text is ignored or rejected by the static gate.

## Runtime-cost tie-break

Program size is the unconditional primary objective. Runtime cost is consulted
only when two complete candidates occupy exactly the same number of cells and
their required static proof gates have accepted the final artifacts. A faster
candidate can never replace a smaller one.

The model uses one context-free table of MK-61 opcode timing classes, expressed
in centiseconds. Operand-dependent operations use their conservative general
class. The score is deterministic and suitable for ordering alternatives; it
is not a promise of wall-clock time for a particular calculator.

The post-layout estimator consumes the authoritative final CFG. Every
externally admitted entry is charged once. With no branch profile, a branch
uses its maximum-cost successor. Every cyclic strongly connected component is
charged for eight traversals. If indirect flow or an external entry cannot be
proved exactly, the estimate is unavailable and cannot affect candidate
selection.

JSON and human `--analysis` output expose the score, unit, CFG counts, loop
bound, policy, and availability reason. A selected equal-size alternative also
records `runtime-cost-tie-break` with the two compared scores.

## Indirect selector seed reuse

`indirect-selector-seed-reuse` removes a separate scalar initializer when an
earlier computed value belongs to the same observable selector class. The
initial implementation uses the fixed `8.<seven BCD nibbles>` result of `K OR`
to initialize an R0-R3 memory selector. Its first indirect access discards the
fractional tail and decrements both representations to exactly 7. This is an
opcode/consumer property, not a recognition of source names or a game formula.

The separately ranked neutral candidate also reuses the existing complete-call-family
invariant-recall proof before natural selector addresses are fixed. This lets common
operands move into a helper without artificial padding at already frozen addresses;
the composed candidate still has to win on final emitted cells.

`stable-indirect-selector-family-reassignment` adds up to eight deterministic
allocation alternatives within that transaction. A fixed data constant can serve
a different complete flow family while an address-only or proved retunable selector
serves the displaced family. Calls, jumps and conditional branches are admitted;
mutating low registers, writes, aliases and incomplete target sets are rejected.
The existing deferred-selector reconciliation and natural component solver must
prove the final runtime addresses and all data projections. No provisional
selector mismatch or non-decreasing complete candidate is published.

The pass runs before physical layout and only with wholly symbolic control
flow. Every incoming execution context must pass the producer. The speculative
store must not expose or overwrite a live register value on any other path.
Ordinary reads, counter-loop uses, indirect-flow uses, aliases, independent manual
entries, unknown targets and observations before convergence are rejected. A relational
proof follows X/Y/Z/T, physical last-X (X1), hidden X2, decimal-entry state and the selector through the exact
call/return CFG. The transformed CFG is independently rebuilt. Search is bounded
to 256 predecessor steps and 100000 relational states; exceeding either bound
rejects the candidate without changing code. One moved store replaces a literal
and its store, saving one cell; no runtime emulator is used for acceptance.
An opt-in candidate also admits two incoming producers: its two stores replace
the literal/store pair with no immediate saving. Automatic selection regenerates
this candidate independently and requires a strictly smaller proof-valid final
layout. Target sets shared by several call contexts may include more registers;
the first-use seed proof still determines the exact target 7 in its own context.
An unobserved scratch-register difference may cross a typed resumable prompt
only with completely equal visible/hidden stack state. The proof follows the
authoritative resume and manual-phase edges until the register is overwritten
or canonically initialized; any intervening ordinary or aliased read rejects
the candidate. A prompt is not treated as permission to forget live differences.
For a typed terminal `halt`, no later source instruction can observe Z/T. The
display/result pair X/Y, saved X2 and canonical selector must still agree.
Closed-entry dot may restore equal X2 when X is also equal, without demanding
equality of dead deeper slots. Resumable stops retain the full-stack requirement.

## Stable indirect selector family reassignment

Post-layout search may exchange complete indirect-flow families between a
fixed data constant and a retunable selector. The fixed constant keeps its
data value; exact component placement brings its new target to the address
that value already denotes. The retunable family follows the displaced target.
The search is independent of selector-seed rewriting and accepts only proved,
non-growing intermediate layouts, with strict final size repayment.

Calls and conditional or unconditional jumps share this mechanism. Manual
continuation anchors retain their protocol and command identity. Runtime-written
selectors, uncertain aliases and unproved data projections are rejected. Final
preload and late-bound charge annotations are rebuilt from the delivered
values and CFG, never used to manufacture a missing target proof.

## Symbolic address cache normalization

An over-window listing in analysis mode contains provisional address bytes.
Direct-target proofs take ordinary numeric targets from the IR, never by
hardware-decoding those display placeholders. Only an explicitly encoded
formal operand is decoded through the calculator's address-space model.

An ordinary encoded address attached to a symbolic label is a cache, not a
second fixed target. Removing a preceding cell must retain the label's command
identity and rebuild its byte. Finalization publishes the normalized artifact,
not the version carrying the stale encoding. Explicit numeric addresses, raw
operands, executable overlays and side-space aliases keep their separate
physical-address contracts. Emulator tests cover both relocation and rejection
boundaries, using the production byte-code emitter.

An admitted empty-return continuation is also a physical constraint, not a
relocatable return label. Component placement pins that command to the original
hardware address and checks the address again in the final CFG. Moving other
helpers must not silently change cold-start or empty-stack return behavior.

## Exact decimal remainder correction

The `exact-decimal-remainder-correction` IR pass removes a sign/zero control
diamond around a scaled signed fractional quotient. For
`r = frac(int(x) / m)`, it replaces `m*r`, followed by adding `m` when the result
is nonpositive, with `m * (frac(r - 1) + 1)`. It matches typed opcode/data-flow
structure, not source function names, labels, comments, or a particular game.

This is an exact-decimal transformation, not a real-arithmetic modulo identity
applied blindly to rounded calculator values. Its positive integer divisor
must be `2^a * 5^b`. With `p = max(a, b)`, the proof requires `p <= 7` and
`m * 10^p <= 100000000`. The original and replacement share the same possibly
rounded quotient. Its fraction has quantum at least `10^-p`; the subsequent
shift by one and all scaled numerators fit eight significant digits. Thus no
additional rounding is introduced, including for very large ordinary inputs.
Nonterminating divisors and insufficient precision fail closed. Emulator
counterexamples pin both exclusions: widths 3 and 128 cannot be admitted.

The correction must have a single entry, while incoming edges to the retained
join label are allowed. Raw/error artifacts, numeric/formal address geometry,
opaque indirect control flow, protected roles and manual stepping through the
rewritten body are rejected. Argument-ABI roles on untouched symbolic calls
are preserved and do not freeze unrelated code. The replacement preserves the ordinary decimal
X/Y/Z/T contract, last-X1, hidden-X2 continuation and return-stack behavior.
One literal divisor and both conditional branches are removed; the replacement
cost includes its five arithmetic/literal commands. Multi-digit divisors save
more cells than single-digit ones. Compiler and emulator regressions cover
unrelated names, multiple divisors, signed/fractional and rounding-boundary
inputs, metadata barriers and independently entered blocks.

## Proof-closed post-layout repayment

Компонентная раскладка может временно добавить не более двух ячеек моста, только если обычная раскладка не удовлетворяет доказанным адресным ограничениям. Такой промежуточный артефакт не публикуется напрямую.

Одинаковый downstream pipeline применяется к исходной и кандидатной раскладке: `error-padding-code-overlay`, `address-code-overlay`, затем terminal/cyclic. После каждого выбранного этапа заново строится authoritative CFG. Выросший кандидат принимается только тогда, когда его доказанный конечный размер строго меньше доказанного конечного размера baseline; равенство и неполное доказательство отклоняются. Это общий size-first механизм и не использует имена программ, функций или исходные паттерны конкретной игры.

## Interprocedural region fusion

Selector-entry materialization also uses the calculator's automatic decimal
stack lift. An explicit `B-up` is removed only when every incoming path closes
number entry with a direct call, a stable indirect call (`R7`-`Re`), or a direct
store. Open digits, `Enter`, raw code, manual protocols, and unresolved incoming
flow cannot establish this premise. The delivered CFG rechecks the premise;
the original stack/X1/X2 convergence and selector-address proofs still apply.
The compiler reports this saving as `callee-hole-automatic-entry-lift`.

Entry-mode analysis and the delivered selector proof share the terminal-stop
policy: only a compiler-owned, unanchored terminal halt cuts fallthrough.
A resumable pause, raw stop, or manual protocol retains its continuation,
even when marked terminal. This avoids a fictitious open-entry predecessor
when a called helper is physically placed after a terminal halt, without
assuming that an ordinary pause cannot resume. ROM contracts compare the
stack, previous X1, and keyboard restoration of hidden X2.

Numeric targets may bypass zero-width labels following a terminal halt. A
label-only predecessor with no incoming edge is not itself a runtime entry:
the optimizer consults the authoritative, model-specific execution graph and
requires a closing instruction on every incoming call context. External roots,
raw/manual labels, resumable stops, and incomplete graphs reject this proof.


### Encoded counter preservation in post-layout indirect flow

A matching physical destination does not prove an equivalent branch. Post-layout
direct-to-indirect conversions compare complete labelled execution contexts:
instruction identity, encoded program counter, branch direction, continuations,
manual/resume entries and mapped return frames. Only matching direct/indirect
opcode families through stable R7..Re are admitted. A side-space helper whose
implicit return depends on crossing F9 cannot be shifted or canonicalized merely
because its entry still names the same logical label.

Selector rebinding updates both physical and encoded target metadata together.
A compiler-owned canonical selector remains canonical during subsequent address
shifts; later contractions must not reintroduce an alias whose continuation was
already rejected. Both selector allocators reserve the possible data registers
of indirect reads and writes. An unknown indexed target set normally reserves
every stable selector register. A counter-mutation recall whose source result is
discarded permits reuse only after bounded, exact-CFG propagation proves that
the fetched word disappears from X/Y/Z/T, X1 and X2 before any observation on all
paths. Both allocation stages share this proof and prefer wholly unused registers.
Such reused registers admit only ordinary decimal selectors 00..99, never dark
or super-dark words that could affect machine state when fetched. Unknown writes,
live reads, raw instructions and incomplete control-flow proofs remain barriers.
The final acceptance gate repeats the nonobservation proof after all relocation
and stack transformations; the discarded-value annotation alone is insufficient.
If later finalization removes every indirect-flow consumer, the target obligation
is vacuous only when the delivered CFG is complete and fresh selector preloads
are also unused as direct or indirect data. An unannotated surviving indirect
command is not evidence of consumer removal.
Data preload identity comes from explicit `lowered_data_value` provenance, not
the public source-register map (which omits compiler constants). Semantic
lowering records the original data value; flow-only helper addresses carry no
such fact. Rebinding preserves the recorded value, and only exact equality with
the delivered value establishes an unchanged data preload. Missing or changed
provenance fails closed. Finalization fingerprints and preload compatibility
checks include this proof metadata.

Indirect selector proofs interpret delivered word spelling, not floating-point
equality. Order-zero negative fractions (including signed zero) retain their
sign when the integer part is extracted. For an explicit negative order
`-n`, ROM uses its BCD units digit: let `r = 1 + ((n - 1) % 10)` and
`s = max(0, r - 3)`. It shifts the eight-digit mantissa right by `s`,
fills vacated digits with zeroes or nines according to the sign, and changes
the order to `-n + s`. R0-R3 then decrement the resulting mantissa,
R4-R6 increment it, and R7-Re omit that counter update. Thus orders
`-4..-10` land at `-3`, but `-14..-20` land at `-13`.
Flow and memory decoding use the resulting address digits. Exact write-back
includes leading-zero boundary words and can be evaluated again for repeated
accesses. The selected target alone is not a data-preservation proof:
`-2E-7` targets 00 but becomes `-9.9992000E-3`.

Every immutable-constant reuse in the IR pass and post-layout backward/grouped/
fixed-point passes requires the common literal-write-back preservation check.
It admits equivalent ordinary nonnegative integer spellings such as `1E3`
and `1000`, not numeric equality of fractional or sign-filled words.
Scientific literals take precedence over ambiguous hexadecimal spelling; use
`0x1E3` for an explicitly raw BCD word. Write-back retains the raw-word type
so a subsequent evaluation cannot reinterpret its mantissa as an exponent;
literal-preservation checks also retain this distinction. Mutating nondecimal
BCD counters remain unproved and are rejected. Unsupported mantissa carry/borrow,
excess precision and unsupported exponent forms fail closed. ROM tests cover
both signs, counter classes, order decades, addressed memory, exact stored
words, repeated accesses and destructive-constant counterexamples.

Control-flow relocation is additionally checked against delivered selector words,
not just instruction metadata. Immutable preloads and newly allocated selectors
are both included. A fixed-point address coincidence must not redirect an
existing consumer to a neighbouring command when an operand is removed.
Invariant words use a no-write proof; runtime-charged values use execution-state
value flow. Physical destinations and noncanonical entry counters must agree
with the final typed CFG. Unknown affected bindings reject the transaction.
Rebinding retains the complete preload provenance rather than rebuilding a
partial preload record. Each subsequent layout pass receives the latest
selector words together with their matching items; older preload snapshots
must not win a register-keyed merge after stop-tail deletion. A compiler/ROM
regression checks terminal defeat after the last missed shot in Wumpus.
Marked decimal address charges may change their two digits only after both
original and rebound runtime bindings prove. The control-flow comparison then
normalizes those independently checked digits in a private image; unmarked
literals, malformed charges and unknown stop/entry contracts remain rejected.

For a newly allocated selector, a failed side-space candidate gets at most one
additional trial with the canonical encoding of the same destination. Both
trials need the complete transport proof and have the same cell cost. Existing
user/data-owned selector values are not changed by this fallback.

Compiler-marked address/code overlays are compared using private byte images.
The executable value is independently encoded from each final address operand;
the published IR keeps both roles of the cell. The proof can match a continuation
that bypasses an unobserved single-target BP, but not a call, return, condition,
state-changing operation or externally observed command. A changed executable
operand byte is rejected before the candidate is published. These control-flow
checks complement, rather than replace, selector mutation, data, X2 and raw
return-address observability obligations.

The CFG uses the selected memory profile: 105 cells for stock MK-61, 112 for
expanded MK61S. Oversized analysis layouts stay in a separate unplaced logical
space; they are not implicitly aliased onto physical calculator memory.
Regression coverage includes successful canonical fallback, preserved F9
returns, rejected broken returns, encoded operand ownership and an executable
address-byte overlay. Hardware comparisons of stack, X1, dot-observable X2 and
terminal continuation use the stock MK-61 ROM; expanded-profile graph tests do
not claim 112-cell ROM coverage.

This family does not change accumulator origins or numeric representations.
Sharing a numeric value with a continuation address needs a separate proof of
all arithmetic and observable uses. In particular, translating a floating-point
accumulator by an address-sized constant is not justified by real-number
algebra: MK-61 decimal rounding can change comparisons and tie-breaking.

The candidate belongs to the bounded IR-recovery cost family in automatic
search, alongside callee-hole/return-suffix composition. It does not inherit
the generic unknown-candidate cost that could exclude it before comparison.

Terminal symbolic jumps into straight-line returning leaves (at most 32 IR
operations) are also compared in call/return form. This exposes a shared final
callback rather than only a common prefix. Expansion alone is never published.

Selector stability is not a stack-preservation proof: even an R7..RE charge
overwrites X and may lift Y/Z/T. The ordinary charge ABI must prove that this
difference disappears before dispatch. Otherwise the compiler compares the
X/Y/Z-preserving ABI, with X1/X2 convergence and bounded return-depth proofs.
The same obligation is checked again on the delivered artifact. Late selector
rebinding updates both digits and owned proof annotations atomically; suffix
outlining preserves charge-entry provenance for the predecessor check.

`callee-hole-boundary-normalization` exposes short, symbolic tail-call wrappers
before the existing callee-hole outliner compares repeated regions. Local
suffix extraction can otherwise hide a larger common region behind different
call boundaries. Matching uses typed operations and call identities, never a
source program, procedure name, comment, or game-specific arithmetic formula.

Wrapper expansion is limited to an eight-cell straight-line prefix. Protected
or raw operations, indirect/opaque calls, fixed-address operands, and observable
boundaries are not expanded. Dead internal entry labels may disappear only
when no direct or typed indirect reference remains. The existing sum/difference
canonicalizer is reused with an additional continuation proof: differences in
physical X1 and hidden X2 must disappear before any observation on every called
entry. Source call provenance is retained when a wrapper boundary is exposed.

A shared selector entry can preserve live X/Y/Z with `B-up; address; PP entry`,
followed by `store selector; F-reverse` at the shared entry. This clobbers T and
last-X1; it is allowed only when a common equality analysis proves that those
values, and any X2 difference, are erased before use on every leaf path. The
same analysis runs again on final machine code. Every charged entry must retain
its lift/rotation protocol, with no incoming edge that bypasses the lift. The
initial implementation uses a globally unused stable selector register.

The prefix proof explores at most 128 instructions per level and five nested
calls. A separate exact return-stack exploration rejects recursion, unresolved
flow, more than five live return addresses, or more than 10000 proof states.
These are fail-closed analysis bounds, not limits on compiler runtime or source
program behavior. Expansion is committed only when fusion repays all new IR
cells and the resulting call graph fits the return stack. Automatic selection
also compares the complete final layout against its unchanged incumbent, so a
locally attractive outline cannot justify a larger delivered program.

## Matched-call register lifetimes

Register liveness follows a bounded expansion of instruction identities and
return continuations instead of connecting every return to every caller. Direct
calls and indirect calls with complete typed target sets push their own
continuation; nested returns pop that continuation. Loop iterations reuse the
same analysis state. Ordinary stop/resume preserves the pending return suffix.
An empty hardware return targets physical address 01, not program entry 00.

Lifetime analysis uses source termination rather than physical fallthrough at
compiler-owned `StopDisposition::Terminal` stops. In particular, a terminal arm
physically adjacent to its caller must not invent recursion and exhaust the
return-context proof. This applies both to matched-call analysis and to its
ordinary fixed-point fallback. Unentered instructions remain independently
covered. `pause()`, unknown stops, raw operations and manual interaction anchors
retain their continuation; comments such as `halt` do not prove termination.
The shared CFG builder keeps physical stop/resume edges by default and exposes
`terminal_stop_fallthrough = false` only for source-flow proof consumers.
Tests cover terminal versus resumable recursive adjacency, callee clobbers,
unentered code, and compiled/emulated caller values across stops and returns.

Ordinary and early exact-stack DSE require a wholly symbolic control-flow
surface. A stronger lifetime proof does not authorize erasing cells beneath
materialized numeric targets: those deletions belong to the finalization
transaction, which retargets selectors and re-proves the resulting CFG. The
same dead value remains removable before its helper target is materialized.

Per-instruction liveness remains the union of all invocation contexts for DSE.
Register interference, however, is built separately in each invocation before
combining edges. Otherwise two disjoint caller values would falsely interfere
inside their common helper. Callee definitions, indirect may-defs, real
cross-call lifetimes, fixed registers and manual-register anchors retain their
existing constraints. Physically present unreachable fragments remain covered
through conservative unknown caller prefixes.

Raw code, unresolved control targets, resumable-error padding, return depth
above five, or an expansion exceeding 8192 states / 65536 edges selects the
original conservative fixed point. These are proof-complexity bounds, not
execution limits. The analysis changes no arithmetic or source constructs and
does not use program names, function names, or game-specific layouts.

## Postdominating number-entry closure

Post-layout fallthrough stitching can remove a direct jump after a decimal
digit when the target starts with an ordinary direct register store. The
store consumes the unchanged X value and closes number entry before any
subsequent instruction can observe the missing jump's entry boundary. This
extends the existing predecessor-closed proof; it does not assume that any
arbitrary entry-closing instruction preserves X2 or stack behavior.

Raw or operator-anchored digits/stores do not supply this proof. Metadata roles
on the retained target store remain unchanged; they do not prohibit the fold
because the target itself is neither deleted nor replaced. All existing
command-identity, external-entry, return-stack,
selector, and final-artifact checks still apply. Emulator comparisons cover
multi-digit, fractional, exponent, and Enter-prefixed input, subsequent numeric
entry, decimal-point/X2 observation, and physical last-X. Ordinary digit-to-digit
fallthrough remains prohibited because it concatenates two numbers.

The final callee-hole proof also accepts a retained selector-entry store reached
directly from its bound decimal literal. It re-derives the selector value and
leaf address from the final digits, proves an uninterrupted literal and a
closed predecessor (or explicit Enter), and rechecks the entry rotation and
stack equality. The shared store's other incoming edges each retain their own
charge proof; only the literal must have a single uninterrupted entry path.
Raw or manually anchored entry protocols, stale annotations, skipped digits
and missing stack repair are rejected. No removed jump marker is trusted as a
substitute for this final-code proof.

Size attribution keeps a shared suffix's cells in one physical region, while
its register-read closure also follows ordinary fallthrough between adjacent
regions. Such an edge contributes no call cells. This prevents a removed tail
jump from hiding persistent inputs read inside the shared continuation.

## Indirect counter mutation and value production

An indirect recall through R0..R6 updates its selector register, but delivers
the selected memory value to X, not the new counter. A mutation-only lowering
therefore discards the indirect result and invalidates cached X facts. A
value-producing update forwarded into a display or expression explicitly
recalls the updated counter before forwarding it. This contract is shared by
unit increments and decrements; ordinary mutation-only uses keep their
one-cell implementation. Emulator facts distinguish the selector write-back
from the recalled value, and compiler regressions exercise both direct display
and arithmetic consumers with unrelated canary values in other registers.

## Final helper-entry ABI composition

After ordinary candidate selection and final layout, the size-rescue search
revisits a finite neighbourhood of function-entry choices on the selected
option set: one-X shared-expression entries, sign-normalized parameters, and
stored X/Y parameter entries. It compares all nonempty subsets, at most seven,
on one immutable seed rather than greedily accumulating whichever option was
enumerated first. Already fitting programs keep the previous one-X probe;
the additional subsets are explored while the requested size remains unmet.

Every alternative is re-lowered and fully laid out before comparison. Exact
final-layout proof-input fingerprints share finalized work, while each option
set still passes its own static proof gate. Failed lowering or proof retains
the incumbent. An ordinary intermediate with unresolved or out-of-range
addresses is not rejected before this final-layout attempt: placement can
repair those addresses and reveal a smaller valid artifact. The existing
size-first/runtime-tie-break comparator selects
the result; no source names, game identities or bytecode templates participate.
The chosen combination and before/after cell counts appear in the optimization
report as `final-helper-abi-refinement` (or the existing one-X report name).

## Interprocedural X2 convergence for shared continuations

Moving an identical continuation into a shared helper can change the hidden
X2 value because its return now executes after that continuation. The equality
proof follows ordinary resolved calls and all proved indirect-call targets
until the difference is overwritten, instead of rejecting every nested call.
It checks the callee instructions with the same stack/X1/X2 transfer model as
the caller. A return synchronizes X2 from equal visible X, ending the proof;
the analysis never guesses a callee summary or an unmatched return destination.

Reading old X2 before convergence, unknown targets, raw/operator-controlled
entries, non-converged cycles and the existing finite state bound all reject
the candidate. Side-space direct calls remain outside this ordinary-entry
proof. The separate final-layout CFG and return-stack checks still apply.
This supports structural continuation sharing without identifying a source
program, procedure name, formula or fixed address. Synthetic emulator tests
cover nested calls, repeated returns, visible stack, physical last-X and an
explicit decimal-point observation of X2.

## Reachability-scoped empty-return policy

An optional empty-return destination is a hardware continuation policy, not
an unconditional CFG entry. Intermediate layouts may place an address operand
at that destination while every reachable return still has a caller frame.
Such an unused policy neither rejects the layout nor adds an execution edge.
If exact return-stack exploration reaches an empty return, its destination
must resolve to an executable command. The same check applies to paths reached
after resumable stops and typed manual input. Missing destinations, operand
cells and unknown empty-return behavior still fail closed when actually used.

## Stack-carried scalar delta canonicalization

Indexed decimal updates share one normalized expression between input-lifetime
analysis and emission. Existing `packed_add` and `digit_add` macros are expanded
through their language definitions, then treated like explicit arithmetic.
A single-use exponent input can remain in X or Y through literal `+`/`-`
adjustments and products with independent simple coefficients. The complete
expression tree is retained: no coefficient is dropped, products are not
reassociated, and `10^(index - 1)` is not replaced by a rounded coefficient.
This keeps equivalent index conventions eligible for the same indexed-update
and shared-callback lowering without recognizing source names or a program.

Every additional use of the exponent input, effectful coefficient, unsupported
exponent expression, and existing lifetime/selector violation rejects this
stack-input proof. The usual lowering remains available. A stack-first update
also restores operand order before noncommutative subtraction; a preloaded
old element already has the correct order. Emulator cases cover one-based and
shifted indices, nested products, subtraction, a repeated-input rejection, and
preservation of unselected bank elements.

## Reachability-aware empty-return layout anchors

A resolved empty-return policy is a hardware rule, not by itself a CFG edge.
Natural-target placement pins its command identity only if the authoritative
execution states contain a return with an empty return stack. This includes
all typed manual-resume entries. When every reachable return has a caller,
the old occupant of the policy address may move; the physical policy address
itself is retained unchanged for the rebuilt final CFG. Final identity-trace,
call/return, stack and X2 equivalence checks still apply. Synthetic positive
layout/emulator coverage is paired with rejecting reachable-return and
manual-resume counterexamples.

## Provisional resolution versus delivered addresses

Only explicit analysis resolution may keep an over-window logical address as
an unencoded placeholder. Artifact length alone never enables this mode.
Internal fixed-target identity collection opts into analysis while the final
resolver uses the requested delivery mode and target profile. Thus layout can
still improve an oversized candidate without making a 254-cell dispatch look
executable on an MK-61. Explicit formal side-space operands retain their
separate encoding contract; expanded target profiles use their actual window.

### `empty-return-selector-release`

A same-width indirect jump through a stable R7-RE selector may become `В/О`
when its sole proved target is physical 01 and every reachable execution
context has an empty return stack. This shares the empty-stack premise with
`post-layout-empty-stack-loop-return`; unknown destinations, unreachable
sites, return frames and mutating R0-R6 selectors fail closed. The final CFG
must preserve external entries, execution states and successors, and indirect
memory targets. The physical empty-return continuation remains 01.

This is a neutral transaction stage, not an independent size reduction.
Stable-selector family reassignment may consume it only if every old flow use
of that selector was removed. The existing preload rebinder must also prove
all remaining numeric/data projections before the selector adopts another
complete family. Ordinary inverse-swap candidates are retained separately.
There are at most eight selector pairs and two layout attempts per pair;
the empty-return proof is cached once per selector register.

Only the final downstream artifact may compete on size. Exact placement
re-proves runtime selector decoding, CFG, call/return and stack/X2 behavior.
Compiler/core fixtures and emulator checks cover repeated manual resumes,
full stack and register observations, nested calls, fixed numeric constants,
unknown targets, written selectors and observable selector data uses.

Integer-selector emulator probes distinguish raw debugger zero-padding from
hardware-observable values: `00000001` and `1` are compared numerically only
for the known integer selector, while display and stack observations remain
exact. Separate hardware register-recall and indirect-memory probes check
that the padding difference cannot change those observations.

## Finalization companion-selector bounds

An atomic cell-erasure transaction can restore an immutable data selector's
absolute target while relocating unrelated address-only or certified fractional
selectors. Their decimal rebindings must still encode a target in `00..99`.
Finalization therefore feeds those companion identities into the existing bounded
component-placement solver, using the caller's tighter decimal bound when present.
It does not wait for the final runtime decoder to reject an unencodable first
ordering and discard an otherwise profitable erasure.

Bounds are inferred only from the existing stable-preload retuning proof:
exact typed target, literal runtime initialization, no register writes, and either
no data use or complete compiler-owned provenance for the retunable data family.
Ordinary data recalls, generated setup expressions, mutable registers, ambiguous
targets and missing certificates cannot acquire a flexible bound. Final CFG,
call/return, stack/X2, indirect-memory, data-projection, absolute-target and runtime
selector checks remain mandatory. This extension is local to deferred-selector
reconciliation transactions; unrelated speculative layout frontiers are unchanged.

Explicit lowering variants also receive the existing bounded, strictly shrinking
finalization fixed point after their late layout. This lets earlier rejected DSE
compose with later selector release, just as it does for automatic candidates.
No source, helper name, register assignment or application is recognized.

A retunable fractional selector is not required to encode address `00`.
Canonical delivery may remove the trailing zeros that would have carried that
address, while other addresses in the same certified family remain valid.
Companion-bound inference therefore searches the finite allowed address domain
for a proved alternative instead of treating one failed probe as proof that the
selector is fixed. The selected final value still has to pass the ordinary
runtime decoder and data-projection proofs. Generated setup values and
uncertified data reads do not gain rebinding rights.

### `stack-carried-pow10-computed-coefficient`

Indexed updates by `coefficient * pow10(index)` can retain the index and old
array element on the calculator stack even when the coefficient is an
arithmetic expression, rather than just a variable or literal. This extends the
existing indexed pow10-delta lowering and its memory-target and call-site
proofs; it does not recognize program names or substitute reference bytecode.

The shared analysis and emitter accept identifiers, literals, unary negation,
and binary `+`, `-`, `*`, `/`. They compute left-to-right stack pressure as
`max(pressure(left), 1 + pressure(right))` and require at most two temporary
slots. The coefficient must not read the carried index. Calls, indexed loads,
and deeper expression trees use ordinary lowering instead. For example,
`rate / 10` and `(rate + offset) / 10` fit; `rate / (divisor + offset)` does not.

The original association of the coefficient and exponent is retained. In
particular, this rule does not replace `pow10(index) * 0.1` with
`pow10(index - 1)`: those expressions need not round identically on MK-61.
The selected lowering is reported in optimization JSON/explain. Emulator
coverage includes both signs, integer and fractional exponents, unrelated
array banks, compound coefficients, repeated-index rejection, stack-pressure
rejection, and rejection of a coefficient containing `random()`.

### `stack-carried-index-update-prefix`

A no-argument procedure may consume a stack-only packed-update index at its
entry and then continue with ordinary statements. The update can be preceded
by a unit decrement of its independent array selector. The continuation must
not read the old index before redefining it, including through another call.
Only the consuming prefix uses the stack-entry lowering; all remaining effects,
branches and returns use the ordinary statement lowering.

This closes the gap between caller-side stack-only analysis, which already
allowed a continuation, and callee emission, which previously required the
update to end the procedure. No array contents, procedure names or game-specific
values participate in the decision. Compiler/emulator coverage includes direct
and decrementing selectors, arithmetic and conditional continuations, and
negative cases with a direct or transitive live read of the index.

The caller-preloaded indexed-value ABI also applies to this prefix, rather than
only to procedures ending in a fractional-report trap. Every call must prove
the exact bank element selected by its unit decrement, and its index producer
must preserve that preloaded element in Y. The coefficient keeps its original
arithmetic association and may occupy at most the two remaining stack slots.
The eventual indirect store performs the decrement; coefficients reading the
selector and continuations writing it, directly or through another procedure,
are rejected. The dead-index proof still covers the whole continuation.
All register placement remains within the selected machine profile.

`predecrement-indexed-stacked-value-update` reports the selected prefix. Tests
exercise successive bank updates, both conditional outcomes, computed
coefficients, live-index rejection and direct/transitive selector mutation on
the stock MK-61 emulator, without requiring RF.

Ordinary continuations use the separate
`preloaded_indexed_update_prefix` candidate option. Its local saving is only an
estimate: moving the selector can change register sharing and dark-address
layout. Automatic search keeps the ordinary ABI, compares completed artifacts,
and revisits this choice with the other helper-entry alternatives. Tests run
both ABIs on the same stock-machine cases and require automatic selection not
to exceed the smaller explicit result.

An ordinary indexed recall which first copies its selector to a stable register
discards that address from the value stack before recalling the element. A
two-command register copy plus rotation and the indirect recall preserves the
same stack projection as one value recall.

### `cached-expression-operand-forwarding`

A known current-X expression need not have a source variable name to be reused
by arithmetic or bitwise operations. With one fresh scalar operand, consume the
cached value directly instead of recomputing or rereading it. Subtraction and
division retain their operand order; duplicate, deferred and stack-only operand
cases use the existing schedulers. The expression fact is cleared after the
operation, and ordinary invalidation still applies before every reuse.

The ordinary scheduler remains available through the separate
`cached_expression_operand_forwarding` candidate option. Selection uses the
completed program, not just the saved recalls: shorter expression code can
otherwise lose a more valuable address-layout coincidence.

#### Tested-intersection reuse in conditional bit clearing

For a full native predicate `bit_and(a, mask) != 0` immediately followed on
its true edge by `a = bit_and(a, bit_not(mask))`, reuse the tested intersection:
`a XOR (a AND mask)`. The predicate and conditional store remain in their original
order. The lowering requires the same collection and mask in both expressions,
and an operand preparation that preserves the collection in Y.

Native K AND and K XOR retain Y. Their seven payload nibbles obey
`a XOR (a AND m) = a AND NOT m`, while both final operations normalize the
leading digit to 8. Consequently the true continuation needs one XOR instead
of an X2 restore gap, dot, complement and AND. This does not assume that the
fractional part is the full result, and does not replace the predicate with
decimal subtraction or update state speculatively.

The stock-emulator contract checks all 256 nibble pairs in all seven payload
positions against the independent Boolean truth table and the unfused native
sequence. Compiler/emulator comparisons additionally cover zero, signed,
fractional, integral and exponent-bearing operands. Changed predicates and
different clear masks retain the ordinary lowering.

#### Preserving an existing X argument while sharing a helper operand

The bounded input-ABI alternative inserts `recall common; swap` at the helper
root. It leaves the helper's existing X argument in place and parks the common
operand in Y, eliminating matching before-call or after-return recalls. A
matching caller swap is removed only inside the same complete-call-family
proof. This is separate from the swapped-return ABI: the emitted location and
command-identity map must prove which permutation was actually chosen.

The relational continuation proof includes X/Y/Z/T, all registers, physical X1
and hidden X2. Reordered operands never establish X2 equality by themselves.
Within a proved open decimal mantissa, a sign edit may pass only when visible
X and its hidden entry context are already equal. Unknown entry modes,
unsynchronized VP, raw/manual swaps and independently addressed commands stay
barriers. The sign transfer does not manufacture equality for parked stack
values or physical last-X.

`pre-layout-helper-entry-operand-abi` applies this proof within the existing
caller-preloaded indexed-prefix layout alternative, before natural selector
addresses become fixed. Ordinary scheduling remains a separate final-size
competitor. Fixed numeric targets retain their geometry; symbolic targets and
surviving calls are reindexed by identity before final CFG/return-stack checks.
No source names, game formulas or numerical input assumptions are inspected.

Stock-emulator fixtures cover the 34-to-32-cell transformation and a
40-to-38-cell variant crossing signed literal entry, complete register/stack
observations at both stops, VP continuation, and direct/indirect call families.

#### Return-operand ABI selection in `helper-invariant-recall-hoist`

Compiler candidate selection compares the existing helper root/plain-tail forms
with a bounded two-result ABI: `recall common; swap; V/O`. The swap leaves the
helper result in X at V/O. A leading caller-side swap after the removed common
recall can then disappear as part of the same transaction. Equal numeric X at
return does **not** prove equal hidden VP restoration contexts: the candidate
marks X2 unproved and requires an independent synchronization on every path
before a restore. The stock emulator distinguishes a delayed-VP counterexample
(`100` versus `1600`), which must be rejected rather than optimized.
This is not an assumption that commutativity kills Y: the relational proof must
preserve every observed register, X/Y/Z/T, X1, X2, return and continuation.

The search adds two output orders per complete helper/register candidate, not
per-call permutation combinations. Existing raw/manual and independently
addressable cells remain barriers. Two inserted helper cells and every erased
caller cell are charged before selection; fixed targets may reject an otherwise
profitable ABI. The emitted item-identity map is authoritative for subsequent
indirect-target checks, including both tail insertions and erased permutations.
The same candidates participate in atomic entry-materialization/recall
compositions and in pre-layout selector-seed repayment. No source identifiers
or game-specific formulas are inspected.

A stock-MK61 synthetic baseline removes three cells from three mixed before-call
and after-return sites while keeping live Y and proving X2 convergence before
an observable post-stop VP continuation. Negative cases retain a different
live Y, unsynchronized VP restoration, raw/manual swaps, independently entered
swaps and fixed-address helpers.

#### Staged arguments and stack permutations in `helper-invariant-recall-hoist`

The common direct-register recall may precede a contiguous bundle of up to
four direct argument recalls rather than immediately precede the call. A
commutative K AND/K OR continuation may also contain up to four caller-side
stack permutations (swap or cyclic rotation). Except for a separately proved
return-ABI swap fold, these commands remain in their original order; only the
common recall moves to the helper root or tail.

The relational proof replays argument preparation, the helper, any moved tail
recall **before** V/O, and the caller's permutations in physical execution
order. It then proves convergence of X/Y/Z/T, X1, X2 and register values through
the bounded continuation. Commutativity alone does not prove the retained Y
operand dead. Raw/manual commands, unsupported effects and external entries
that bypass the moved recall inside argument preparation fail closed.

All complete register candidates and permitted root/tail plans are compared
by exact cell count, including fixed-target NOP padding; ties retain stable
candidate order. A rejected argument-register candidate cannot hide another
proved invariant operand. The search has at most 15 register candidates and
two placement modes per helper, with no source-name or game recognition.
Retargetable entries at a deleted recall follow the first surviving argument
command, not the call past those arguments. Fixed entries retain their
address through the existing padding proof. Final artifact and flow-target
verification remain mandatory.

### `register-web-counter-role-coalescing`

An ordinary `F L0`..`F L3` operation restricts its reaching-definition web to
R0..R3 rather than permanently fixing that web to the original counter. Copy
coalescing can therefore reuse a dead input register as the counter, removing
the initialization copy without a spill. Every use, definition and FL opcode
in that web follows the chosen register; later, separate selector or manual
epochs retain their own constraints. A source needed after the loop, a setup
constant pool, a shared incompatible operand or a raw/manual operation blocks
the reuse. No counter is assigned to R4..RE or Rf.

The common precolored allocator accepts per-node register domains. Empty
domains reject allocation, fixed/preferred colors cannot override a domain,
and domain-constrained unused colors are not assumed symmetric during exact
search. Speculative web coalescing still requests greedy witnesses only.

### `register-web-joint-coloring`

Copy coalescing can recolor the existing reaching-definition web graph when
both original register choices conflict with other value lifetimes. It does
not build another liveness analysis or merge all epochs of a source variable.
The graph retains matched-call contexts, setup-time entry values, shared static
operands, manual/hardware anchors and constant-pool immutability. A successful
precolored DSATUR witness removes a copy store without inserting spills; failure
keeps the original assignment. This speculative step uses deterministic greedy
coloring only, with no exhaustive fallback. Symbolic regions may exceed 105
cells during analysis, but allocation uses only R0..RE and never invents Rf.

### `stable-indirect-selector-operand-scheduling`

For `AND`/`OR`/`XOR`, prepare a stable indirect selector before loading the
other operand when this removes the selector-discard rotation. The selector
must be R7..RE, must not overwrite the other operand, and must have proved
memory targets. Raw/manual protocols and numeric control-flow interiors are
excluded. The result and memory agree, but operand exchange changes retained
Y/Z/T and last-X: every continuation must prove these and X2 converge before
observation. This is not permission to drop the rotation while keeping the
original operand order. Ordinary arithmetic is not assumed commutative for
noncanonical calculator values.

### `callee-hole-proved-observation-suffix`

A display-sensitive operation does not make every later instruction in its
basic block observable. Callee-hole extraction may share an ordinary suffix
using its X/Y/Z-preserving selector ABI when every occurrence proves T/X1/X2
convergence before observation. The sensitive operation itself stays in the
caller; raw/manual operations and unknown effects remain extraction barriers.
Final stack, selector and return-stack proofs are unchanged. The weaker entry
ABI retains its whole-block exclusion. This allows larger shared regions
without depending on source variable names or reordering display preparation.

### `shared-only-logical-register-pinning`

A logical recoloring proves which live ranges may share a register; it need not
freeze every singleton's physical color. Preserve complete shared classes and
their setup-value owners, release singleton pins, and regenerate through the
ordinary allocator for the selected machine profile. Register-bank constraints,
counter register preferences and final artifact proofs still apply. The fully
pinned allocation remains a competitor, so releasing placements is not assumed
to improve the completed layout. Helper-ABI refinement can reuse the same
proved sharing without inheriting unrelated placement decisions.

### `retained-operand-update-compare`

Fuse a scalar snapshot, a native bitwise update, and an equality comparison:

```mkpro
snapshot = state
state = bit_or(state, operand)
if snapshot == state {
  unchanged()
} else {
  changed()
}
```

Native `bit_and`, `bit_or`, and `bit_xor` retain the old left operand in Y.
The comparison can therefore subtract the updated X from the retained Y instead
of recalling both operands. A globally stack-only snapshot needs no register
store; a live snapshot is still stored before the update. Equality, inequality,
reversed comparison operands and negated branches use the same lowering.

An immediately preceding pure producer of `operand` can be forwarded through X.
It runs before the old state is recalled, preserving source evaluation order and
avoiding assumptions about a producer's stack pressure or procedure ABI. The
allocation proof also visits both branch bodies: a later definition of the same
field must not inherit the deadness of the consumed value. Values surviving a
stop, a nested call or an uncovered use retain their registers.

This rule uses opcode stack effects, not a one-bit-mask identity. It does not
recognize program names, coordinates, constants, or a particular mask formula.
Arithmetic updates which pop Y and reversed update operands use ordinary
lowering. Branches which read the old snapshot before overwriting it also use
ordinary lowering.

The former `bit-or-test-and-set-branch` rewrite is retired: testing a raw
`bit_and` result is not equivalent to testing an OR-induced change. A native
format digit can make the former nonzero even without fractional payload bits;
partial overlap with a multi-bit mask is another counterexample. Source code
which intends fractional membership must say `frac(bit_and(...))` explicitly.

Raw AND predicates in guarded set/clear reuse retain their complete native
result. `membership-clear-x2-reuse` replaces the former eager
`membership-clear-delta-branch`: it branches before updating state, retains the
collection in Y, and restores the clear mask from X2 using the required gap.
The Boolean identity `A AND NOT M = A XOR (A AND M)` is not used as a blanket
MK-61 rewrite: the native traces differ for A = 8 and M = `0._______`.
Guarded set reuse likewise does not insert an unrequested fractional extraction.

`compiler_retained_operand_update_compare_preserves_observations` compares
compiled closures with ordinary native listings, covering the three bitwise
operations, condition polarity and order, materialized live snapshots, new
branch-local values across stops, unsupported updates, raw AND predicates,
guarded set/clear, packed format digits and partial-overlap masks. Source-level
4x4 contracts separately compare update-and-test behavior with the original
listing, including nonintegral coordinate masks.

### Logical code addresses and physical entry bytes

Provisional code uses symbolic labels independently of the MK-61's program
memory capacity. Resolving an analysis listing preserves every direct target
as either `LogicalCodeAddress` or `FormalCodeAddress`. A logical target outside
physical memory is printed as `@<decimal-index>` and has no encoded opcode
(`opcode: null` in JSON). It is never truncated to eight bits, including beyond
index 255. Explicit formal entries retain their entry byte and machine-profile
interpretation; their aliased cell does not identify their full semantics.

Resolved CFG consumers, callee-hole entry proofs, target statistics and size
attribution use the typed target rather than interpreting a provisional index
as a physical byte. A typed target that disagrees with a delivered operand is
rejected, so metadata cannot mask a mutation of executable code. Physical-only
address/code overlays remain unavailable until the relevant byte is encodable.

Analysis and oracle tokens may contain logical relocations. Physical token,
keyboard and MK61S exports reject an unplaced image. The stock emulator behavior
digest likewise refuses such an image instead of executing an aliased prefix.
Normal bytecode is emitted only after placement within the selected machine's
memory. This representation is not additional memory in the real calculator.

`virtual_addresses_preserve_logical_control_flow` covers targets beyond 105 and
255, explicit formal entries, stale relocation metadata, rejected physical
exports and ordinary CFG dead-code removal followed by relocation and execution
on the MK-61 emulator. This address separation does not by itself change the
candidate search policy or prove that a pending program fits physical memory.

### Relocatable cleanup before shared-region extraction

Eliding stores while forwarding two assigned arguments to a helper requires
whole-source liveness at the exact consumer statement. A closing brace is not
a death point: callers, branch joins and loop backedges may still observe the
assigned values. The effect-only logical-register CFG and matched call/return
analysis provide this proof; detached statements fail closed rather than being
matched by line number or expression spelling.

The alternative shared-region ordering first runs register/value cleanup to a
bounded fixed point, before extracting a common call skeleton or materializing
flow addresses. Current-X forwarding, stack-lift preservation, X2 proofs, dead
stores and register coalescing use their existing safety checks. This lets a
register freed by one cleanup enable the following extraction instead of becoming
available only after address-sensitive lowering has frozen the layout.

This is an ordering candidate, not a global replacement of the ordinary
pipeline: an early deletion can lose a profitable address/code overlap. Both
orders compete using the complete proof-valid final artifact, with size primary.
JSON/explain records an effective early phase as `relocatable-ir-cleanup`. Raw
cells, manual input boundaries and unresolved callees retain their ordinary
conservative treatment. The phase neither adds registers nor changes the target
profile; standard MK-61 allocation still has only R0 through RE.

### Register copy coalescing by reaching-definition webs

`register-web-copy-coalesce` extends copy coalescing from whole register names
to connected definition/use webs. Reaching definitions and backward liveness
use the authoritative execution graph, retaining distinct caller return stacks.
All definitions reaching one emitted operand are joined: different invocations
cannot silently change that instruction's register ABI. Read/modify/write and
conditional memory definitions are joined conservatively.

Entry values retain their setup registers. Indirect memory/flow operands, loop
counters and ordinary entry values may have later independent lifetimes, but
compiler-owned constant-pool colors cannot acquire newly retargeted writes:
later passes may introduce further constant recalls beyond their current uses.
Indirect memory/flow operands, loop
counters, manual input and display-sensitive operations pin only the webs they
touch, rather than every unrelated lifetime of the same register. Copy pairs
require an exact recall predecessor on every admitted entry. Interference comes
from definitions against live values, excluding only the equal source of that
copy; later source/destination writes still prevent divergence.

The bounded greedy merge uses only the source or destination's existing color,
and checks every interference edge before changing an operand. It allocates no
new register and never uses Rf. A successful merge removes only the copy store,
preserving the recall's stack and X2 effects. Unknown flow/memory, raw code and
fixed numeric address geometry fail closed. Symbolic targets beyond 105 remain
eligible during analysis; final physical layout still must fit its target.

The existing copy-coalescing candidate runs this before outlining and again in
ordinary IR cleanup. A final replay also tests actual recall/store pairs on the
fully refined incumbent, before and after late data-pool allocation; identical
option sets are not retried. Whole-program size/proof comparison decides whether
the result is selected; no source variable, helper name or game identity is used.

### Guarded equal-entry register lifetimes

The logical allocator can share two scalar states with the same explicit
literal setup value when every write of either state is followed by a new
definition of the other before any feasible read of its old value. This is a
bounded, demand-driven refinement of the common matched-call lifetime graph;
ordinary live-in/out sets remain conservative for other clients.

For each queried old value, its next definitions cut the proof graph. Backward
reachability identifies the remaining possible readers. A unique-entry
`recall r; Kmax; store r; subtract; zero/nonzero branch` chain retains the old
`r` on the nonzero-difference edge: selection returns one input and leaves the
other available for comparison. The proof uses no ordering assumption about
zero and never infers input equality from a rounded zero difference. The
[MK-61 manual](https://djvu.online/file/yu7hPysU3evvO) documents selection of
one of two inputs; stock-emulator cases pin the selection/comparison premise,
including the zero quirk, signs, fractions and large/small exponents.

If only that edge can reach an old-value reader, bounded integer constant
propagation can retain a sentinel through the loop and rule out its final
reader. Global caller-context facts seed the demand proof. Read-only scalar
setup constants also seed disconnected entries; mutable setup values do not.
The compiler checks physical writes before associating a preload with a logical
or physical-anchor name. Inlining the last call does not disable the proof.
For a complete compiler-owned program the guarded proof starts at instruction
zero and ignores definitions in unreachable matched-call contexts. Ordinary
live sets and standalone IR analysis remain conservative about disconnected
entries. An actual branch into such a fragment makes it reachable again;
unresolved transfers still reject the proof. No physical register or program
memory is invented: the stock MK-61 allocation universe remains R0 through RE,
with 105 physical cells. Rf is not a stock MK-61 storage register.
Manual interaction
forgets X/entry facts; may-defs invalidate constants. Unknown memory, raw code,
extra entries into the select chain and proof-work exhaustion fail closed.
The proof budget limits analysis, never execution of the user's loop.

The allocator gives a proved-disjoint pair a common color preference even
when the wider equal-literal class contains incompatible fixed loop counters.
Interference and precolors remain authoritative. No source/game/helper name
is recognized, no instruction is replaced with a stored listing, and the
standard target still has only R0-Re and 105 physical cells.

### Stack equality across matched call/return contexts

Callee-hole entry repair and arithmetic boundary normalization first use their
cheap straight-line equality proof. If equality has not converged inside a
callee, the shared proof may continue through the authoritative execution CFG
into its actual caller. Each entry is seeded in every reachable return-stack
context, with a maximum of five physical return frames. Branches require equal
conditions; memory stays equal because stores require equal X. Unknown targets,
raw code, manual observations and stops with unequal stack components reject
the rewrite. The final artifact uses the same cross-return proof.

The analysis tracks X/Y/Z/T, physical last-X and decimal-entry X2 independently.
Merges keep only equality facts true on every incoming path. Decimal digits
must be safe for both possible shared entry modes. A finite monotone worklist
handles loops without guessing an iteration count; unresolved CFGs and proof
budget exhaustion remain conservative failures. Logical intermediate addresses
above 105 are not confused with encoded dark-side addresses or additional
physical memory. This proof allocates no registers, including Rf.

### Late literal preloads in unused physical registers

`late-literal-preload` revisits data allocation after IR cleanup. A register
removed from the executable memory footprint may hold an ordinary two-to-eight
digit integer even if its former source variable still has an allocation name.
All setup owners, direct uses, loop counters and possible indirect memory
targets remain reserved. An unresolved memory target or raw code rejects the
candidate; Rf is never an additional standard register.

Replacement requires a proved automatic stack lift at numeric entry, a closed
consumer, and X2 convergence across the existing exact call/return CFG before
observation. Leading zeroes, exponent/sign continuations, manual interaction,
and movement of fixed flow targets fail closed. Literal savings rank the pool
choices deterministically. The candidate then reruns complete layout and the
ordinary proof gate, competing against leaving the register for flow selectors.
Only a better complete artifact is selected, reported as
`late-literal-preload-selection`; a locally shorter literal is not sufficient.
CFG equality proofs classify address-taking opcodes with a complete instruction,
not an orphan opcode. Exact branch/call edges come from the authoritative graph;
an equal condition does not itself observe a differing hidden X2 value.
Matched returns also propagate the pending inequality into their exact caller
continuations instead of treating a control-flow barrier as a data observation.
Every path must still converge before a stop or a real stack/X2 consumer.
Ordinary digits join the open-entry and fresh-entry equality transfers. They
require equal visible operands and never claim an X2 overwrite without knowing
entry mode; decimal-point and exponent restorations retain their stricter gates.
The data-pool alternative is compared after the incumbent's other refinements,
so taking it cannot discard a smaller existing demotion or helper-ABI result.

### Deferred fractional selectors and logical targets

Return-transparency and recall-removal proofs resolve typed indirect-call targets
against logical operation identities, including targets beyond physical program
memory. A single exact label or logical index is enough; encoding it as a hardware
address is deferred to final layout. Typed metadata is authoritative: an unresolved,
empty, or multiple-target set cannot fall back to a legacy numeric comment and prove
a different callee transparent. This does not relax physical export validation or
the existing stack, X2, selector-writeback, and return-stack proof requirements.

`stack-lift-recall-forwarding` handles the case where a register's value is
already in X but deleting its recall would lose a required stack lift. It
replaces a direct recall with `Enter` only after the shared CFG value proof and
X2 exposure proof succeed. The replacement keeps one physical cell and the
required stack duplication, so fixed numeric addresses do not move. Removing
the register read can then expose its store to ordinary DSE. Raw/manual cells,
opcode-role bindings, unknown flow, and observable X2 restoration are rejected.

`flow-x-reuse` accepts exact typed CFG targets, including labels beyond the
physical program window and finite indirect target sets. Missing targets still
reject the pass; fixed numeric targets retain their layout guard. X facts use a
worklist to reach a fixed point rather than an iteration limit tied to small
programs. Indirect selectors invalidate their own whole-word X aliases even in
the stable register class, since address decoding can modify fractional data.

Dead-source residual-temporary reuse is guarded before allocation by an
effect-only source projection into the shared IR liveness solver. Closing a
source block does not kill a state value: branch joins, loop backedges, and
matched caller continuations remain in the graph. Both the overwritten source
and the elided temporary store must be dead at the block exit. A possible
callee write is not a guaranteed kill. Facts are rebuilt after each accepted
rewrite, and speculative match actions are deep-copied so a rejected candidate
cannot mutate the source. This proof is independent of physical code addresses.

While an ordinary candidate still exceeds the target budget, the normal search
also composes dead-source residual-temporary reuse with its initial lowering
seed and current best lowering. Both roots are captured before evaluation and
deduplicated by the canonical option key. This bounded closure reruns lifetime
reasoning after representation changes, when new dead producers may be visible;
the ordinary proof gate and final physical-layout ranking still decide whether
the result wins. It does not require `MKPRO_BEAM_SEARCH` or a source identity.

Selector writeback proofs distinguish a numeric preload from an injected raw
register word. Actual numeric setup stores a positive subunit literal such as
`0.5` as `5e-1`; stable indirect flow preserves that word. Normalization is exact
and limited to eight significant digits. If normalization would change the
target already bound by the surrounding layout, the proof rejects the candidate
rather than silently changing the edge. Ordinary `14.375` still loses its
fractional part. Short negative constants are not fixed points either: `-850`
becomes `-99999850`, so later display/data reads cannot reuse it unchanged.
An eight-character integer spelling with leading zeroes is not an eight-significant-digit
fixed point: numeric setup of `00000010` stores normalized `10`, whereas an
indirect call writes the denormalized bank word. Complete-word proofs require
a nonzero leading mantissa digit; numeric projections have their own narrower
proof. Any computed-setup provenance, including a source-line marker alone,
excludes a purported stable literal.
Emulator facts execute setup instructions, not only register injection, to pin
these distinctions.

Optional multi-step search (`MKPRO_BEAM_SEARCH`) separates the best delivered
candidate from the unexpanded search frontier. An already expanded incumbent
cannot occupy a later round's beam slot again: a locally larger, proof-valid
enabling state may therefore survive to expose a smaller successor. Equal-size
frontier ties use the canonical option key. Each selected round frontier also
enters final physical-layout ranking; being larger before target binding is
not itself a reason to lose that candidate. The existing width/depth bounds
remain search heuristics, not a claim of exhaustive or globally optimal search.

Direct-flow opportunity discovery counts logical command targets even when an
analysis artifact is larger than physical program memory. A profitable
fractional-constant candidate may reserve a representable two-digit carrier
without requiring that its current address already reaches the prospective
callee. The seed is not a target constraint: the existing component-layout
solver chooses a command identity, its placement in `00..99`, and the delivered
selector preload in one proof-checked transaction.

A stable, literal register whose ordinary reads all immediately apply `K{x}`
can be a flexible selector even before its first indirect-flow use, provided
the discarded data component is dead after every new selector writeback.
Rebinding requires the same canonical integer width and identical fractional
suffix, so it cannot silently lose a mantissa digit. Runtime writes, raw data reads,
manual observations of the unprojected recall, indirect memory uses, and
computed setup expressions prevent this proof. New compiler seeds use at most
six fractional digits alongside the two address digits; speculative savings
are not accepted as a substitute for the final data-value proof.

The transformation reuses natural-target layout, command-identity retargeting,
call/return and stack/X2 equivalence, and independent runtime-selector decoding.
Logical addresses never become wrapped hardware bytes. Only the complete
relocated artifact can be exported to a physical calculator. Candidate reports
identify deferred layout separately; selected size is measured after placement
and remains the primary criterion.

`Stable` means absence of the R0..R6 counter increment/decrement, not absence
of writeback: an ordinary `14.375` used by `K PP 8` becomes `00000014`.
`K{x}` cannot recover the lost fraction after that call. The command-identity
CFG therefore proves that the changed word is overwritten or never observed
on any continuation, including return paths and cycles. A normalized
negative-order encoding such as `1.4375014E-1` instead retains the whole word
while supplying mantissa digits for address 14. The decoder's `transformed`
address bits and its `result_value` data word are distinct in that case.

### Discarded indirect reads and selector relocation

A compiler-generated indirect recall used only for its counter mutation still
reads a physical data register. If its target is unknown, authoritative
post-layout analysis retains the complete R0..Re alias set. An empty target
claim, raw code, or a memory write cannot acquire this implicit contract.

Retargeting an unwritten canonical decimal address preload may ignore such a
data use only after a separate, bounded execution-graph proof. The proof follows
both branch directions and exact call/return contexts, tracking equality of
X/Y/Z/T, physical last-X (X1), and the hidden entry copy X2. A store of unequal X,
an authored stop, a manual interaction, a raw/unknown operation, or an entry-mode
barrier before convergence rejects the rewrite. An observation-free cycle is a
finite equality-state fixed point, not an unbounded path simulation.

The source-level discarded-value annotation alone is never sufficient.
Fresh digit entry requires an established lift context; in particular, Enter
and call/return boundaries must not invent another stack lift. Numeric-only
address rebinding remains restricted to 00..99 and does not change either
profile's physical limit: 105 cells for stock MK-61, 112 for expanded MK61S.

Contracts: native/tests/post_layout_control_flow_test.cpp and
native/tests/finalization_selector_bounds_test.cpp cover complete alias sets,
both branches, helper returns, successful cell erasure, and rejected visible,
last-X, exponent-entry and Enter/digit observations.

### Packed-BCD horizontal-fold constant independence

The Horner threshold fold materializes its decimal scale as the constant `10`
through ordinary literal/preload lowering. It must not recall the source
popcount accumulator as an implicit constant: initialization and writeback by
a separately matched one-hot/history kernel are not preconditions of a partial
Horner rewrite. Constant reuse is subject to the normal immutable-preload and
dataflow proofs, not to the presence of another optimization report.

Every packed-loop header invalidates one-time entry X aliases before reloading
its FL counter. `F L0` updates R0, not X: neither the next indexed-bank selector
nor a rotated-loop zero selector may reuse the preceding packed result as a
counter value. Loop rotation explicitly initializes its zero selector.

The horizontal fold's backedge enters the addition before `K[x]`, including
the digit retained in Y in each reduction step. Jumping directly to `K[x]`
would silently discard all but the last digit instead of computing a sum.

`emulator_packed_bcd_partial_horner_preserves_threshold` checks both traversal
directions on the stock ROM. It covers counts from `0` to `21`, mixed seven-digit
inputs and rejection of an unproved non-octal mask.

An ascending prediction loop advances its bank selector from zero, while a
descending update takes the low bit first. The update must use the previous
history for every weight. Only after the last weight can it discard the oldest
digit and prepend the saved input. When the input register also serves as the
ascending selector, the loop resets it together with the prediction.

The one-hot update recognizes both `bit_and(delta, sin(delta))` and
`bit_and(delta, cos(delta))` when the two operands read the same private
correction. It keeps the correction in X, duplicates it and emits the
selected trigonometric opcode in the program's angle mode. A user-defined
function with the same name retains its own semantics.

For three bit planes, an explicit `d = entered(0, 9)` followed by `d %= 8`
can use `bit_and(10 + d, 7.7777777)`. The leading digit anchors the word,
and the first payload digit holds the three low bits. This requires all uses
of the input to belong to the matched score, update and history operations.
An adjacent copy of the prediction for the preceding display can be stored
when the prediction is loaded for comparison, before it is encoded.

### Sharing packed-loop registers and helper addresses

The final layout can move a continuous resume from a dead store to the
following recall. The input stays in X until the encoder consumes it.
The pass checks that a direct overwrite precedes every read of the store
destination. A single-step input command keeps its own store.

For a bounded integer quotient followed by truncation, the compiler
intersects the safe multiplier intervals for every possible numerator.
It reserves a rounding margin and picks an eight-digit mantissa whose last
two digits address the relocated split routine. The compiler checks the
selector's exact writeback before sharing it between calls and arithmetic.
It can start with either a direct call and a preloaded divisor or an
indirect call and a two-digit divisor in the instruction stream.

In a closed pair of loops, a shifted single octal digit can share R0 with
the next Horner countdown. The compiler evaluates every admitted digit.
After three shifts each leaves 4, so `F L0` takes the outer edge and leaves
3. Setup supplies the first count. The descending loop decrements its own
bank selector, freeing the former digit register for repeated calls.
The low-plane mask can also address the horizontal fold when its payload
and writeback survive the new use. Each candidate must reduce the total
cell count after relocating the helper bodies and all their callers.

`emulator_zagaday_tsifru_corrected_revision_preserves_history_and_ui` compares
the display, score, next prediction, history and all three weights with the
handwritten listing after each move. It also checks a different threshold
and scoring expression that shift both helper addresses.

### Independent post-layout deletion candidates

Selector and stop-tail packing enumerates candidates in deterministic source
and preload order. A failed relocation/value proof rejects only that candidate;
other selectors, branches and stop tails remain eligible. After each accepted
deletion the candidate set is rebuilt for the new geometry. The existing
successful-rewrite bound remains unchanged, and duplicate zero/stop matches
are considered only once per layout.

Stop sharing requires matching stop disposition and roles, no raw/manual stop,
a word-preserving stable selector, and a delivered-value proof at the added
indirect consumer. It cannot turn a terminal or unknown stop into a resumable
one, or trust a preload after an unproved overwrite. Synthetic compiler/ROM
tests preserve a rejected shim branch while accepting a later independent
one-cell merge, including repeated resumptions and stack/X1/X2 observations.

### Shared current-X operands of binary calls

The fallback lowering for native binary calls must keep two operands even
when the second is a unary chain rooted in the current X. It reuses the
existing unary-chain analysis and emits one Enter before the chain, rather
than destructively reusing the first operand or materializing a store/recall
pair. This also covers aliases and the reversed operand order of exponentiation.
Independent operands keep the ordinary lowering path.

The compiler/ROM regression matrix covers AND, OR, XOR and native max, unary
chains, aliases, a computed left operand, identical operands and independent
operands. It compares the result, Y/Z/T, X1 and a decimal-entry X2 observation
with literal ROM sequences.

### Constant-demotion candidate provenance

Constant-demotion discovery requires the original lowered data value of each
preload. A numeric address added by control-flow packing is not a data constant:
trying to suppress it cannot free a data-pool register and can poison later
preload-suppression proofs. Unknown origins and nonnumeric/formal address words
are not eligible; ordinary compiler data constants retain the existing cost
ordering and suppression rules. Failed suppression reports the delivered
preloads rather than an opaque static-proof rejection.

A suppressed numeric literal may coincide with a generated flow address, most
notably `0` and `00`. Such a preload is exempted only when it has no original
data-constant provenance, has a nonraw typed indirect consumer, and the complete
final-artifact target/data-value verifier succeeds. Unknown, stale, or
data-observable selectors still fail closed. The same verifier feeds candidate
acceptance and the emitted suppression proof report.

### Source-derived counter dispatch

Counter programs use the ordinary register allocator, match lowering and function bodies. Program and function names do not license a replacement listing: `+= 2` must not become a unit increment, and pause/halt behavior comes from source statements. Indirect-flow regressions apply every artifact's complete setup, resolve logical state names through its allocation, and compare game state, display, X/Y/Z/T, X1 and a decimal-entry X2 probe. A discarded counter read is not automatically permission to borrow every possible source register.

### Register values across typed manual input

Stable-register value flow follows validated `entered()` phases from their exact prompt/store predecessors, including encoded return frames. At each phase, X and number-entry state become unknown while data registers keep predecessor values; the phase's store then invalidates its destination. These are in-graph dependencies, not independent roots initialized from setup. Untyped, detached, or mismatched manual entries fail closed. Consequently proof-valid indirect call packing can reuse spare selectors across manual input without assuming that entered data leaves a written selector unchanged. Unit and ROM regressions cover multi-phase input, repeated called protocols, source-register overwrites, malformed roots, formal-frame mismatches, and X/Y/Z/T/X1/X2 preservation.

### Stationary indirect cyclic suffixes

A one-cell-over-limit standard-profile artifact may remove a straight-line helper's explicit return when its final command lands at A4 and physical 00 contains a shared return. Besides symbolic direct calls, the proof admits complete indirect call target sets whose labelled command identities remain at exactly the same physical addresses. Indirect jumps, unlabelled interiors, removed-return entries, moved targets and incomplete maps are rejected. Final call-site witnesses are reindexed and checked independently.

The terminal/cyclic pipeline also evaluates this rule without requiring a terminal-report idiom. It can compose a transparent startup return and proved empty-stack main-loop returns with the suffix rewrite, but publishes only a net reduction. It rebuilds the authoritative CFG and resume/return-stack identities and independently derives the delivered stable selector at each indirect call before and after rewriting. ROM tests cover repeated calls and resumptions, X/Y/Z/T/X1 and a decimal-entry X2 probe. The 112-cell MK61S profile never inherits the stock A4-to-00 wrap assumption.

Startup normalization separately proves convergence of the manual-start digit-entry/lift context. An inserted return can make the first digit push the previous X into Y when the original manual entry would overwrite X; dot/exponent entry can even alter X itself. The shared stack-equality domain follows all authoritative paths until X/Y/Z/T/X1/X2 agree, rejects an unequal read/store/stop, and keeps sign/Cx entry context conservative. A ROM negative witness exposes different Z/T despite equal displayed scores. The selected-artifact finalization repeats the suffix proof after late indirect call packing, so a size-neutral startup layout can repay its cost without a source-specific exception.

### Rooted main-prefix placement and recall normalization

Natural-target component placement can keep the main entry at physical 00
while splitting a safe fallthrough suffix behind a two-cell BP bridge. The
earliest fixed helper target supplies the split bound; both fixed and bounded
target identities are remapped before reusing the existing component solver.
The bridge is charged against the cell-saving budget and the fallback cannot
recursively split main again. Final CFG, return-stack, stack/X2 and selector
proofs remain mandatory; active digit entry and observed return continuations
are not movable merely because their numeric addresses fit.

A configured empty-return destination is not itself an external entry.
The layout reserves it only when the authoritative labelled execution graph
contains a reachable return with an empty caller stack. External/manual roots
and actual return frames remain protected independently. Missing execution
contexts fail closed.

Stable indirect flow can change a positive integer's retained bank word
without changing a subsequent typed recall: values in 1..99999999 normalize
to the same complete X word. The data proof now distinguishes this read
projection from full bank-word preservation and admits typed direct/indirect
reads, not indirect writes or opaque/manual observations. Zero, negative
values, fractions, raw words and computed setup do not inherit this integer
rule. In particular, zero followed by VP remains a negative ROM witness.
Tests cover all positive mantissa widths, all selector counter classes,
stack/X1 and decimal-entry probes, plus numeric setup with leading zeroes.

### Selector writeback in register-alias dataflow

Every indirect memory access resolves and writes back its selector before the
load/store. The X/X2 alias and value analyses invalidate old selector-dependent
facts even for R7..Re; stable means no counter increment, not preservation of a
fractional word. A known self-store then establishes its new X/register equality.
Unknown store destinations invalidate all potentially stale dependencies.

Branch-target recall removal uses the same ordering. An indirect condition,
an indirect-store prefix or a called helper cannot preserve the old selector
alias by the shortcut for an immediately preceding recall. Independent exact
post-store value proofs can still admit a redundant read. Compiler-pass and ROM
regressions cover all three counterexamples, the common CFG X-reuse pass,
unknown destinations and the positive self-store case.

A single flexible selector's preferred old address is only a fast first
candidate, not a fixed constraint. If that geometry costs padding or a split
bridge, the planner also evaluates bounded rebinding through the complete
relocation/data/stack proof transaction. Only a proved strictly smaller result
replaces the preferred candidate. The alternative cannot recurse again, and
a failed proof leaves the original candidate available.

The shared recall-removal engine also proves the discarded indirect command's
selector writeback dead on every CFG continuation. A later read, indirect alias
or called observer blocks deletion even when X already equals the recalled
data value. A complete intervening store kills that obligation. Unknown flow
or memory targets and manual interactions fail closed; direct recalls retain
their existing path without the extra liveness walk.

### Indirect selector writeback and dead memory operations

`IndirectSelectorWritebackLiveness` is shared by redundant-recall removal, X2 scratch restoration, and DSE. An indirect load or store cannot disappear merely because its loaded value or destination is dead: the selector writeback must also be unobserved on every CFG continuation, or be completely overwritten before any read. Stable R7-Re selectors are not exempt. Calls, indirect aliases, unresolved targets, and manual interaction barriers are included; the immutable pass input shares one lazily built CFG. ROM regressions cover dependent and independent X2 expressions, DSE composition, and a called selector observer.


### Typed display observations and continuation liveness

Source-emitted `pause`, `read`, and `halt` stops carry the compiler-owned
`typed-display-observation:xy` role. It states that X and preview Y are public
display values; it is not inferred from a comment, a discarded-load flag, or
the stop disposition alone. The indirect-read proof still requires equal
physical X1 and hidden X2 at the boundary. Raw instructions and explicit manual
interaction protocols retain full-state barriers.

The equality analysis carries any remaining Z/T difference through every
authoritative resume edge, including both stack-lifting and non-lifting equal
numeric input and plain continuation. It accepts only if the difference is
erased before use or reaches a genuinely terminal typed display. It does not
reset taint at a stop, assume input clears the stack, invent return frames, or
apply this protocol to resumable errors. A rotated deep-stack value, observed
preview Y, missing role, stale terminal/resume graph, or manual protocol rejects
the candidate.

The same proof models `/-/` immediately after a register recall: ROM facts
establish that it signs the recalled X and synchronizes X2, preserving Y/Z/T
and physical X1. No such fact is inferred across an intervening instruction,
call, or return. Subsequent numeric entry remains conservative. Synthetic ROM
cases cover different discarded data, repeated observations, input with and
without stack lift, a decimal-entry X2 probe, and negative continuation cases.

The display role is address-neutral only on a well-formed typed stop. It must
not disable exact-decimal remainder correction elsewhere in a symbolic
program, or identical terminal-display prologue sharing. Those passes retain
the role unchanged, reject unknown/additional layout roles, and never interpret
the same spelling on another opcode as permission to move it. Shared terminal
tails must have identical observation contracts; a stronger full-state stop
cannot be replaced by a weaker display-only stop.

### Register-aware terminal region sharing

`register-aware-tail-sharing` couples register allocation to terminal-region
extraction. Candidate keys abstract direct Store/Recall operands, but keep all
other instructions, indirect selectors, call targets and terminal destinations
exact. Matching never depends on a program name or a source-level formula.
Manual interactions, display-focus operations, stops and layout roles cannot
become abstract region operands.

The register-web analysis builds its exact matched-call execution graph once
for a batch of requests. Each request joins all corresponding static operand
webs before coloring. These joins constrain physical homes; they do not assert
equal values or authorize deleting stores. An interference edge inside a joined
group rejects the request. Entry values, manual/hardware operands, unreachable
definitions, immutable pools and the R0-R3 FL domains remain anchored or
constrained. Unknown register effects, non-symbolic flow and raw operations
fail closed. No Rf register, spill, extra call or arithmetic rewrite is used.

Group and pair requests are deterministic and deduplicated. Each coloring uses
the existing bounded greedy witness solver, not exponential fallback search.
Identical recolored opcode streams are outlined only once. The local consumer
accepts a recoloring only together with a strictly smaller shared-tail result;
recoloring alone is never reported as a size improvement.

Automatic search tries this package on one finalized over-budget incumbent.
The ordinary candidate remains intact. Full layout and the ordinary static
proof gate must succeed before size-first/runtime-cost comparison can select
the new artifact. The option is part of the compile cache key, and JSON/explain
reports distinguish local sharing from `register-aware-tail-sharing-final-selection`.

The separate `shared-call-tail` rewrite checks raw/manual barriers both when
collecting candidates and when replacing occurrences. A protected occurrence
cannot be rewritten merely because other unprotected occurrences share its key.

### `matched-return-stack-lift`

The pre-layout stack-lift pass can remove an ordinary `Enter` before a direct
store chain and return when its only effect is dead stack materialization.
Unlike the depth-only scan, the relational proof follows the authoritative
execution graph with exact caller return frames rather than merging unrelated
call continuations.

The initial relation preserves X and physical last-X1, conservatively marks
Y/Z/T and hidden X2 unequal, and requires full equality before any observable
stop. Every evaluating instruction must receive equal operands; all branch
successors and admitted caller contexts participate. The first direct store
closes decimal entry in both executions. Raw/manual commands, protected cell
roles and display-sensitive lift/store/return sites are not candidates.

This is a symbolic pre-layout transformation, not a numeric-address relocation
pass: materialized indirect control flow, numeric/formal direct targets and
orphan operands block it. It respects the interprocedural optimization opt-out
and re-proves each deletion against the current artifact. Unknown execution
contexts and exhausted proof bounds fail closed. No game names, constants or
source formula recognizers participate.

### `helper-callsite-operand-repair`

A common register recall may move from every call site into a helper tail,
with a caller-local swap only where the continuation needs the original
operand retained in Y. Commutativity alone is insufficient: K AND/OR preserve
one operand, and later arithmetic can observe which operand it was.

The bounded relational verifier first tries each caller unchanged. With a
plain helper tail it can replay one leading caller swap as deleted, retaining
the deletion only if the entire continuation proves it dead. If an ordinary
before-call recall instead requires an unpermuted, unprotected commutative
join to retain its old Y operand, the verifier may insert one local swap.
The complete continuation must prove stack, memory, physical X1 and independent
hidden-X2 convergence. All call sites must pass; there is no Cartesian
enumeration of caller subsets. Deleted swaps are checked again for independent
entries, while inserted and deleted cells both participate in fixed-target
accounting and final command-identity checks. Raw/manual and protected
permutations cannot be deleted.

`helper_callsite_operand_repair` is a separate lowering/layout candidate.
The size-rescue search probes it once on the finalized winner after ordinary
entry-ABI refinement. It completes layout before judging applicability:
an early report cannot rule out a proof that needs later resolved call targets.
The complete proof-valid layout competes with the unchanged incumbent under
the existing size-first/runtime-cost ordering. Candidate tracing records the
final size and proof verdict even when the ordinary incumbent wins.
Both the candidate key and explicit-lowering classification include the flag.
The search does not identify games, procedure names or source formulas.

### Stable-selector continuation refinement

Relational stack proofs use a bounded product of the authoritative execution
graph and stable R7-Re selector choices. Taking an indirect edge constrains that
register's next indirect uses to the same encoded target until a possible write.
This excludes impossible sequences of different callees through an unchanged
selector. A conditional's untaken edge establishes no choice. R0-R6 mutating
selectors are never tracked; Rf is not assumed to exist.

Direct and may-alias indirect writes invalidate the affected fact. Raw,
dangerous and manual instructions, stops, and external resume entries forget
choices. Distinct formal counters remain distinct even when they name the same
physical cell; unplaced logical targets use a separate identity domain. Exact
return frames, every admitted external entry, and ordinary stack/X1/X2
observation barriers remain part of the proof.

The product is deterministic and capped at 20,000 states. Exhaustion or invalid
edge metadata publishes no partial proof and falls back to the original
conservative graph. The product is a private data-proof view, not a replacement
for the unique command-identity graph used by relocation. Existing outlining
and stack-transfer optimizations benefit without a game or formula recognizer.
`MKPRO_NATIVE_TRACE_STACK_ENTRY_EQUALITY` reports pruned inconsistent edges;
pruning alone is not reported as a reduction in delivered program cells.

## Typed display observations and exact selector words

Compiler-owned `pause`/`read`/`halt` displays observe X/Y, not an implicit dump
of hidden X1/X2. The stack and finite-mode product proofs preserve outstanding
hidden-state differences through all validated resume/manual phases. A later
read before overwrite still rejects the rewrite; raw and untyped interactions
retain their full-state barriers. This is an observation rule, not an input
range annotation or a numeric-entry-state reset.

The selector product proves a fresh numeric buffer independently from
automatic stack lift. Cx and Enter may begin an exact one/two-digit selector
without promising a Y/Z/T shift or hidden-X2 equality. The proof starts unknown
at every external entry and retains raw/manual barriers; it does not import
cold-start assumptions from another value analysis. Unknown low-register
recalls still retain every declared callback alternative.
`mkpro.selector_entry_word_compiler_and_rom` covers both directions and ROM
call/return behavior without any source-name or game-pattern recognition.

### Computed finite images and closed selector geometry

Finite-mode representation discovery accepts independently certified computed
inputs, starting with `K sign`, as well as literal seeds. The packed-sign proof
checks every matched call context. A demand marker supplies no value assumption;
unknown/raw words, an independent entry into the following store, or an unproved
producer invocation reject the image. Rows remain indexed by execution context
rather than an arbitrary union of signs.

The existing finite decoder grammar selects a stored encoding and prices the
producer decoder together with all consumers. A binary decoder must have an
independent automatic-entry-lift certificate. Its lost T, physical last-X and
X2 stay unequal until independently killed. A new proved producer can begin
another epoch after the previous carrier became private; its store reactivates
the relation. No spare register, source rewrite, raw-BCD assumption or game
recognizer is needed. A two-consumer compiler/ROM fixture shrinks 28 to 25 cells;
this synthetic saving is not a size claim for a pending example. Negative cases
observe X1/X2 or provide an uncertified raw input. Repeated epochs and both signs
are covered separately.

The closed and deferred selector products now transport a fresh integer buffer
through the same independently certified stable indirect flow when a compiler-owned
transported prefix requests that analysis. Closing geometry does not discard the
fact. No fresh-entry fact is invented at an open digit, raw cell, unknown entry
or unsupported edge. Cx/Enter remain value-only certificates, not automatic lift.
The shared closer table additionally records `K sign`; 25 ROM entry-prefix/sign
cases pin its next-digit lift, visible stack, last-X and decimal-entry shadow.

### Using a finite phase as both coefficient and callback address

Finite coefficients can also supply a callback address. With
`expected_mode_only("deg")`, the compiler may replace a two-digit selector charge after a phase
toggle with one `F tg`. The stored signed word remains the right operand of
multiplication; only its copy is used as an address. Both signs must produce
the requested entry on the first *and subsequent* indirect calls. Final
placement rechecks the label, selector ownership, raw-word operations, callback
edges and the angle contract. A different word with the same decimal scale
does not necessarily reach the same address. Without a DEG contract only the
angle-independent alternatives compete.

The destination need not already occupy the address decoded by the word.
The compiler can place the handler at that address if every path to a call
uses the rewritten charge or a proved independent destination. A call that
can still see an old initializer, a data read of the selector, or a separately
pinned entry blocks the move. Distinct address equations compete after layout;
only the size of the bound executable counts.

A coefficient read through a temporary can participate too. If a phase
transition also writes an accumulator, each direct recall is checked on its
own: it can use the phase register only when both physical words are identical
in every reaching context. Later reads of a winning score still use the
accumulator. This change is size-neutral on its own and competes only together
with a proved coefficient encoding and its final placement.

At finite predicate exits, arithmetic sign, integer and fractional extraction
read the live X on either edge. Entry-editing operations such as `VP` and
`/-/` still require a fallthrough proof. A numeric match does not establish
equality of last-X or the entry shadow. Private-register death at an input
boundary is checked across all selected callback contexts.

## Context-exact external-entry facts

External entry is identified by command identity, encoded PC and the complete
physical/formal return stack. A called instruction at the same physical cell
as Main or a manual resume is not another external entry. The shared resolver
fails closed if an advertised entry has no matching execution context; data
products retain all matching rows conservatively.

Finite-image reaching definitions, relational/epoch roots, numeric bounds,
fresh-entry propagation, packed-sign origins and guarded liveness use this
context distinction. It preserves genuine input invalidation without injecting
unknown register values into an ordinary call through a shared startup return.
The independent compiler/ROM fixture shrinks from 31 to 28 cells, including
full register, stack, last-X and entry-shadow comparisons. Negative cases retain
real resume invalidation and reject mismatched encoded PCs/return frames.
This fact does not authorize moving a dark entry, changing its instruction
route, retuning a data word or discarding a future observation.

## Joint contextual copy elimination and prefix placement

`joint-contextual-copy-layout` requests equal register homes for direct copies
from the same producer, then uses the ordinary interference/entry proof. It
does not identify source functions or games. Complete delivered initial values
are analysis facts, not immutable constant-pool ownership. A source-location
annotation alone does not turn a scalar initializer into a generated expression.

For each shared copy, exact PC/return contexts independently prove one of:

- The stored word cannot be observed before a definite overwrite or private exit.
- The incoming old register domain is finite and integral, and exact decimal
  replay proves the producer path a fixed point for every admitted value.
- Every member of the complete reaching-definition set is excluded by the
  existing guarded demand proof; no external entry or possible alias is omitted.

Only these alternatives together authorize removal of the store. The preceding
recall requires separate stack/X1/X2 non-observation and already-closed numeric
entry in the retained predecessor. Typed input and public X/Y observations
remain boundaries; untyped stops, unknown aliases, raw cells and unknown proof
roles fail closed. Oversized logical code is not additional stock memory.

If deleting two cells opens a hole before a fixed target, the layout alternative
may interchange an unconditional BP with a bounded prefix of unchanged direct
register transfers. All other callers enter that same moved prefix. The old BP
can disappear only after its X2 effect is hidden; the new BP needs closed entry
on every invocation and an independent X2 continuation proof. Rooted labelled
CFG transport verifies every removed transfer, extra bridge, input phase,
canonical/formal path, operand and return frame. All unchanged indirect entries
keep their exact positions, and final selector binding is re-proved before
publication. A locally smaller but unplaceable candidate is not accepted.

Only after ordinary ABI, profile and representation-root exploration is
complete does a dedicated lane close retained artifacts. It cannot alter
earlier pruning or spend an older beam. Each root carries its real lowering
options; emitted PCs remain in that owning memory model throughout finalization,
including source-ABI replays and retained continuation seeds. A public feature
label never resets the internal optimizer profile or changes a seed's PCs.
Completed cross-model roots require the existing opcode/selector/execution/return
identity certificate before target-model setup, addresses and reports are rebuilt.
Rejected transfers remain rejected roots, not relabelled executable candidates.
Hardware-sized budgets are projected to the stock root's physical window; an
explicit larger analysis budget is retained unchanged. Both normal-budget and
analysis-budget RF contracts compare complete finalized roots and cached results.
The lane
regenerates setup/listing and runs the ordinary static gate. Budget-only
failures can be rescued only by a proved artifact fitting the requested limit;
unrelated errors and non-fitting results are never relabelled successful.
Independent cases cover 19 to 17, stock 107 to 105 and expanded 114 to 112;
the stock result runs in ROM, and the expanded model cannot leak into stock.
Closed numeric-entry transport through BP and matched returns is explicit in
this lane; older greedy clients retain their independent conservative policy.
When the matching selector-entry store moves before its old tail transfer,
that BP becomes an internal continuation, not a second charge site. Only
matching proof/selector fields authorize this annotation transport; missing,
conflicting or duplicated fields remain obligations for the final gate. The
store and its incoming literal/call/fallthrough proofs are never removed.
An unrelated 22-to-20-cell ROM fixture covers matching and rejected metadata.
Exact-term evaluation rejects unsupported Rf or malformed registers rather
than throwing or assuming an extra stock-machine register. The complete physical
register/effect/preload domain is checked, including agreement between an opcode
and its register name. Shared cell origins recognize only complete numeric
`finalization-cell-origin:N` and `shared-helper-dual-mode-G:origin:N` schemas.
Malformed or extended role
prefixes remain semantic barriers; they are never silently erased.

The unrelated compiler/ROM fixture establishes a 19-to-17-cell baseline with
one dead and one fixed-point caller of the same store. Negative cases retain
non-fixed-point domains, raw/opaque cells, observable physical state, open
numeric entry, live X2 and malformed bridge declarations. Separate nonlocal
ROM facts cover direct predicates and stable R7..Re indirect predicates with
open mantissas/exponents and both outcomes. Work and candidate limits fail
closed; no partial guarded or numeric iterate is a certificate.

## Preloaded finite-state representation

A delivered literal Main initializer can seed a closed two-row negation
automaton. The complete-artifact lane chooses an exact ordinary-decimal
encoding from its product consumers, synthesizes every remaining decoder and
transition, and prices their complete code before placement. It does not select
source names, games, hand-picked initial values or raw BCD templates.

The initializer is replaced only with a complete before/after ownership snapshot.
Generated setup, ambiguous owners, Rf, signed zero, unproved writes, indirect
aliases and unprojected observations reject the candidate. The value encoding
updates data provenance only under this relational certificate; ordinary address
rebinding still cannot retune an immutable arithmetic constant.

The proof starts the encoded relation at actual Main contexts only. Validated
compiler-typed input/resume edges transport the private register relation, not
a fresh setup assumption. X/Y observations and every subsequent memory,
stack/X1/X2 and entry-state use retain their independent obligations. Untyped
resumes and side entries into transformed command groups remain barriers.

Final layout, unchanged selector equations, setup regeneration and the existing
static gate run before publication. This separate post-root lane cannot spend
an older search beam or replace its equal-size incumbent. Synthetic compiler/ROM
contracts cover three products, repeated phases, typed multi-part input and
negative ownership/alias/hidden-state cases. This is not itself a claim that a
pending game has become smaller.

A transition may separately decode its result in X after storing the encoded
carrier. This preserves implicit current-X consumers without restoring memory;
each exact inverse table, additional command and hidden-state effect is charged.
Literal powers with integral exponents -7 through 7 can participate as exact
ordinary decimal operands. Setup regeneration does not establish an equal entry
stack: every Main proof starts with X/Y/Z/T/X1/X2 unequal and must hide those
differences before all observations and future reads.


### Context-qualified copy transport and joint placement

A copied word does not make its destination's entire lifetime equal to the
source. The transport lane proves equality separately at every matched
execution context, forwards only universally equal static reads, and sinks a
remaining definition past a return only where that caller still observes it.
Unknown aliases, source changes, manual entries and unobserved-looking cycles
are checked explicitly. A possible write is not an old-word kill.

New Recall/Store return prefixes have a bounded, explicit relocation
certificate. Only the first command can be a return address; interiors,
external entries, formal aliases and changed frame depth reject. The data
proof separately checks the copied word and non-observation of every changed
stack, last-X and entry-shadow slot through all actual continuations.

The independent complete-artifact lane combines those deferred definitions
with interference-checked cursor/FL epoch anchors and finite preload codecs
before solving placement. Equal delivered initial words may share a home;
a new initial word needs a dead-entry certificate and a setup-stack proof.
Hardware anchors and immutable constant-pool ownership remain constraints.
All decoder, reload and store cells count. Neither a smaller leaf nor a larger
ABI root can displace the incumbent without a smaller, fully closed artifact.
The historical searches retain their own budgets and candidate order.

### Closed-value and allocation feedback

A proved closed toggle can supply a sign after its preserving Store as well as
after Recall. Small exact integral images are separate facts: a fractional
carrier never acquires an integer value by rounding. Sliced guard proofs retain
the carrier dependency and cannot use their own payload as an assumption.

Equal-size allocation is revisited after encoding. Hardware demands, ordinary
equalities and their diagonal products have separate bounded portfolios;
filling the ordinary request budget must not suppress every compound request.
A newly exposed copy Store can be removed before geometry freezes only after
its data/entry proof and an independent rooted relocation certificate. The
Recall stays unless a separate stack/X1/X2 proof removes it.

An initializer home is retired only when its original epoch was actually used
and then moved or eliminated, the final program has no direct/indirect effect
on that home, every initializer is an ordinary literal, and Main setup effects
are unobservable. Typed private terminal observations are required. An arbitrary
unused source owner is not free constant-pool storage.

### Guarded reaching-value recovery

The range analysis can reuse a proved old-word cut after an arbitrary Store.
When walking backwards from an actual Recall, that cut closes only paths on
which the previous word cannot be read before another definition. Every other
path, possible alias and Main entry remains an obligation. Surviving direct
stores contribute their incoming numeric ranges, over exact call contexts.

If every reaching possibility of one context is excluded, only that complete
context is unreachable in the optional data-analysis graph. This is not an
executable CFG rewrite or permission to remove an unrelated branch. Unknown
selected outputs, skipped copies and alias writes retain the old value. Known
indirect writes to other registers no longer disable the entire refinement.
Guarded query batches respect the solver's 64-demand limit and share one work
budget; exhaustion exports no partial refinement.

### Idempotent common entry prologues

A typed two-part input may already run a pure leaf on each argument before
calling a shared helper. Another caller may omit those calls. The compiler can
share the first prologue only when the second caller's complete integer input
image is small and exact evaluation proves identical operations and full
register/stack/X1/X2 state for every pair. The normalizer is discovered from
call identities, not its source name or a particular formula.

The moved pure leaf must additionally be total on an ordinary unbounded keyboard
argument; identity on a few small inputs is insufficient. Raw/opaque operations,
unknown input images, live last-X observations and foreign interior entries
reject. Only the validated ContinuousResume anchor moves to the new outer call;
the preceding single-step input and its protocol stay intact.

A third entry may bypass the initial parameter Store only when its adjacent
Recall proves a self-copy. Added selector accesses require whole-word-preserving
writeback, not floating equality. Complete final call/return depth and input
boundaries are checked before the deferred alternative reaches placement.
The existing two-plus-one ordinary/dark-entry layout solver then prices the
combined prologue and body widths. Unreachable NOP padding before that prologue
needs the exact unpruned CFG; a real entry into the padding remains a barrier.

### Changed-ABI allocation and completed-result reuse

When an ABI changes, old sharing groups are not proofs. A separate collection
probe may treat their colors as preferences on the newly generated logical
graph, respecting hardware instruction-class domains. It uses bounded coloring,
then regenerates under ordinary hard assignments and rechecks interference.
The preserved and singleton-fallback roots remain independent alternatives.

Reaching-definition identities use dense bit rows internally. This changes
representation and allocation cost, not union, kill, ordering or interference
semantics; ROM tests cover identities beyond the first 64-bit row.

Completed public compilations have a separate eight-entry, mutex-protected
cache keyed by the same complete source/options key as profile compilation.
Only finished results are inserted; immutable continuation snapshots, proofs
and root reports are preserved. A profile-cache hit alone must not repeat the
outer ABI/layout search. MKPRO_NATIVE_COMPILE_CACHE=0 disables both caches.

These mechanisms compete on final proved size. Their individual synthetic or
intermediate savings are not a claim that a pending example fits hardware.

The idempotent entry-prologue transaction considers both one-X and memory-backed
expression entries. A trailing parameter store remains a real memory effect in
the exact equivalence proof. The memory-backed ABI is independently regenerated
after phase/lifetime changes and keeps a separate layout root; no local call-site
size preference can discard it before common entry and side-entry placement.

Changed-ABI collection does not apply old physical aliases during lowering.
It passes their colors only through logical preference metadata, preserving
source-required hardware/bank constraints. Old physical-share directives are
not replayed in this internal collection mode. Outside collection, all requested
hard assignments retain their normal semantics and validation.

### Bounded list-color repair

Changed-ABI allocation can escape greedy color choices even when a two-color
component swap cannot repair them. The existing repair work cap is shared:
component interchange keeps its complete historical work allowance, then deterministic constrained-domain/DSATUR uses only the unspent remainder
search uses the remainder. Hardware pins, instruction domains and every
interference edge remain hard obligations. Exhaustion returns no assignment,
never a partial witness or an invented extra register. Existing successful
greedy choices and the zero-budget legacy exact path remain unchanged.

### Proven nonwinning layout checkpoints

A complete joint-search callback may materialize an equal-size or temporarily
larger layout inside the existing four-cell path debt. This is distinct from
publication: ordinary materialization still requires a strict size improvement.
Every intermediate refreshes address/proof annotations, resolves actual steps,
rebuilds setup and passes the same static gates. It carries its real length; no
fake step counts, widened hardware address space or weakened input contract are
used. The joint frontier still owns cumulative growth, and only an independently
proved winning descendant may replace the incumbent.

### ABI-to-allocation feedback before placement

A moved input prologue introduces new argument definitions which kill the
old caller parameter before the shared body reads it. Recompute exact reaching
webs at that point: the argument can share a chosen output epoch without
forcing the persistent helper field into the same register. The independent
bounded feedback lane composes copy coalescing, typed-input/hardware anchors
and newly available literal storage while addresses are still equations.
All original roots remain candidates; only final proved layout size selects.

### Coupled epoch, helper ABI and layout frontier

The independent coupled frontier revisits finite representation, exact definition-web copy coalescing, paired-input entry factoring and invariant-operand helper ABIs as graph edges, not a fixed pass order. Complete delivered preloads enable guarded lifetime cuts and typed observations; they never remove hardware, selector or immutable-pool constraints. A typed unit projection or paired-input entry shape keeps this frontier reachable after producer normalization has erased a literal call prefix. Every candidate retains command-identity selector equations until final placement. The original search budget and incumbent remain independent, all temporary growth is charged to the unchanged root, and only a smaller completely closed artifact may replace it.

### Reversible dual-mode continuation layout

A compiler-owned dual-mode tail may be reopened as a deferred search node. The inverse rechecks the exact stock-MK-61 side discontinuity, all three caller identities, the straight-line body, independent entries, matched return depth and the existing commutative continuation/X2 law on the expanded graph. Every duplicated tail cell counts against the unchanged root. Encoded selectors remain command-identity equations, not newly assumed physical addresses. A separate bounded frontier composes conditional-region exchange, lifetime and ABI changes before placement; it cannot publish the larger intermediate or displace the independent folded incumbent on a tie. Raw code, another frozen formal entry, missing provenance or a later X2 observation fail closed.

### Composition-depth scheduling

The independent coupled frontier may prioritize deeper proved continuations instead of spending every expansion on a different seed family. At equal depth semantic transformations precede closure-only edges, followed by cell count and deterministic discovery order. Expansion, candidate, depth and immutable-root growth budgets remain unchanged. The historical breadth policy is the default and its incumbent remains independent. Neither scheduling policy may publish an incomplete, unproved or oversized transaction.

### Exact finalizer reuse

A joint-search invocation memoizes up to sixteen complete queries per finalizer policy. Equality includes all executable, typed proof, source, selector and preload fields and the complete optimization report, since static gates may inspect it. Root/options and callbacks are immutable for that invocation; strict and intermediate policies have separate caches. Successful results are copied, complete failures are reusable, and FIFO eviction merely recomputes a query. This changes neither search bounds nor publication proofs.

### Neutral helper ABI frontier

The independent coupled search may retain a complete, relationally proved helper ABI with exactly the original cell count. The ordinary greedy ABI optimizer remains strictly size-reducing. Candidate enumeration keeps distinct eligible helper families, not just one local winner, while bounded selection and all alias, entry, stack/X1/X2 and matched-return proofs remain unchanged. Equal size is not permission for growth or standalone publication; the complete composed layout still has to beat the independent incumbent.

### Raw single-digit decimal scale alternatives

The documented `H * Y` law for a single raw A..D digit in X supplies a decimal power scale for an ordinary normalized Y. Operand order is essential; E/F, multi-digit raw words and an arbitrary raw left operand are not admitted. The ROM boundary matrix covers 3360 signed mantissa/order/zero cases, visible stack, display and continuation; physical last-X is deliberately unequal. See [the primary hardware table](https://sergeanvarov.github.io/russian/mk61/uf/hex.html#id_h_mult_y).

A delivered closed sign orbit can retain all four synthesized raw coefficient alternatives alongside its ordinary encoding. Only a complete normal-exponentiation producer on every incoming context authorizes the product observation; no input range or integer-coordinate assumption is inferred. Direct identity products and explicit decimal projections use the same representation mechanism. Other observations need a certified decoder; aliases, opaque producers, untyped input and observable raw last-X fail closed. Initializer ownership, stack/X1/X2, transitions, selector equations and complete final placement remain independent obligations. The independent coupled frontier retains the existing ordinary choices plus the four arithmetic-equivalent raw word choices; it cannot publish a neutral/larger representation.

### Context-qualified redundant copy stores

A copy store may be erased when every exact call/return context proves either that its destination dies before any later observation, or that X is already the destination's complete machine word. A grounded must-equivalence partition follows direct register and stack copies; typed input forgets incoming stack/hidden words while transporting only certified memory. Unknown writes, extended registers, opaque entry geometry and incomplete graphs fail closed.

Separately, a straight-line pure leaf may certify an identity on the complete finite domain of an actual caller. Demand-driven ranges retain per-execution-state domains even when another caller makes the joined physical item unknown. Identity evaluation is exhaustive exact decimal evaluation, not sampled floating point or a source/formula recognizer. Only canonical positive one-digit input words and a normalizing final arithmetic command are admitted; numeric interval endpoints alone do not certify word equality, and raw, fractional, denormalized, non-total or observable arithmetic supplies no identity. Budget exhaustion exports no partial fact.

The transformation removes only a closed-entry store and independently transports the original full rooted CFG and all return frames. It remains a separate candidate alongside copy forwarding, coefficient encoding, allocation and helper ABI choices; command-identity selector equations and final placement must still close before publication.

### Normalizing-load value numbering

Memory words and their direct-recall views are distinct value-number slots. In particular, FL and indirect counter updates write eight-digit denormalized integers; a direct recall normalizes an ordinary positive one-digit integer in X without modifying memory. The ROM matrix checks all eight nonzero mantissa positions for digits 1..9 across all fifteen stock registers, including a subsequent store, not merely display formatting. Interval endpoints never imply canonical memory.

Grounded contextual GVN transports exact raw copies and separate recall-view congruences. A copied store may preserve only its recall view when its current X is certified canonical and every future use before an overwrite is a direct recall. A possible selector, FL, indirect alias, opaque observation or unknown value blocks this alternative. Pure-helper summaries attach only to their actual caller's canonical input domain; a load may certify that input even when its source memory is denormalized. Hidden stack/X1/X2 and numeric-entry operations are unchanged, the original full CFG and return frames are independently transported, and final allocation/layout still decides whether to publish the saving.

### OR-payload selector range transport

The numeric interpreter retains the same ROM-certified positive `8.<seven BCD payload nibbles>` class used by indirect-selector seed reuse. It is independent of ordinary-decimal bounds: payload digits may be hexadecimal. A stock predecrementing memory selector R0..R3 truncates this exact class and writes the denormalized integer 7; later certified counter accesses continue as 6,5,4. Possible self-stores join the written X rather than pretending the counter survives, and another bitwise opcode, opaque producer, unknown class, unsupported selector or incomplete proof supplies no fact. These facts feed ordinary range, helper-identity and allocation/layout analyses; they do not change a command or waive any alias/CFG proof.

### Transitive value-origin allocation preferences

An independent bounded lane proposes equal homes for a copied destination and earlier producer definitions reached through copy/helper-argument chains. It fairly enumerates destination families rather than exhausting its budget on the first scalar's definition history. A helper may transform its input: provenance is only a preference, never an equality theorem. Complete definition-web allocation independently proves noninterference, hardware classes, aliases and typed phases; contextual normalizing GVN then proves any enabled store deletion, and complete selector/layout closure selects the final artifact. All historical allocation candidates retain their own portfolio.

### Guarded memory-shape feedback

Demand-driven numeric proofs export a separate canonical-source fact for a direct load, before normalization. Completed guarded reaching-definition refinements may establish it even when the unconstrained physical register joins an obsolete definition. GVN uses that independently proved invariant to equate a raw memory word with its recall view at the exact original execution state. Canonical X alone never implies canonical memory; counter writeback and possible alias/skipped-output cases remain negative tests. Private progress-product state IDs are not exported, and no partial or exhausted proof becomes a word equality.

Completed guarded definition/use proofs also export explicit unreachable execution states, separately from unknown numeric values. Only exclusion of a complete reaching-definition set, followed by reachability from every external root, can supply this certificate. Contextual GVN may omit those data-analysis contexts, but keeps the original complete CFG for independent relocation and return-frame validation. Missing ranges, unknown inputs, partial alias information and budget exhaustion never imply unreachability. Positive and negative shared-helper tests distinguish an impossible old-word caller from unknown and genuinely reachable callers.

When a shared store is equal in some callers but still live in others, the unresolved callers receive exact-context definition/use demands for every possible observation of the destination. The existing guarded lifetime solver must exclude all of them before that caller counts as dead. Unknown guards, indirect aliases and opaque observations remain demands, not assumptions. The combined word/guard proof shares one bounded work budget; only its completed certificate can authorize erasure, and the original full CFG is still independently relocated.

Guarded demands discover ordinary direct-register zero/sign checks independently of max-selection windows. This merely selects scalar guard facts for exact bounded propagation; it never assumes the branch outcome. Main numeric-entry uncertainty, unknown inputs and writes still forget facts, and conditional max retention still requires its separate selected-definition cut.

### Finite-orbit return selector reuse

A delivered ordinary finite carrier whose only writes are independently checked self-negations can supply a return selector as well as data. The compiler proves a canonical definition on every path to each new use, checks both complete machine words and their stable zero-address writeback, and rejects aliases, raw/unknown definitions and pre-existing selector families. It batches eligible conditional return operands without adding a register or initializer. Explicit identical-`В/О` aliases are validated in the complete rooted control transport, with unchanged labelled interactions, canonical formal paths and every return frame. Both X2 continuations retain their independent proof; numeric equality alone is insufficient. The joint frontier carries new selector origins into allocation and placement rather than freezing the local saving.

### Quantized pure return completion

An ignored return may share the final `В/О` of an existing pure helper. The compiler derives ordinary per-context input bounds, uses an initial integer quantizer to obtain a complete finite image, and exhaustively proves the remaining arithmetic total without unknown operand/last-X/X2 reads. It separately proves all changed stack/X1/X2 values unobservable and both numeric-entry boundaries closed. The helper is moved, not copied; incoming branch labels still skip to its retained final return, while physical fallthrough alone executes the extra pure body. Exact rooted control transport accounts for the additional execution without inventing a frame or altering a saved continuation. Every original data/address equation remains pending until joint placement. Unknown domains, traps, memory effects, observed results, noncanonical/external paths and exhausted proofs fail closed.

## Exact X2 analysis hot path

Existing abstract states are borrowed by reference rather than copied into a
transient optional before each transfer. Optional-input callers retain the
same absent-state behavior and use the same transfer engine. Comparison and
nullable joins borrow their operands as well, without temporary optional
state copies. Both the present and absent join cases preserve the original
register-memory projection policy. Exact structural
equality includes all entry, VP, shape, memory and transient fields; it is
separate from the existing semantic fixed-point equality.

Plain decimal mantissa entry uses a bounded ASCII scanner with the same
optional minus, required integer digits, optional point and eight-digit limit
as the previous regex. It does not normalize raw syntax, trim whitespace or
admit exponent/BCD forms. Exhaustive short-string and boundary regressions
compare its domain with the previous grammar. Borrowed/optional transfer
matrices compare every abstract field for all edge and entry policies.
No proof, candidate, fixed-point or layout budget changes.

Completed X2 flow proofs may be reused within one absolute-layout transaction.
The bounded, synchronized cache keys every typed instruction field, the exact
return-context trace and the external-entry command set; it does not key only
bytes, labels or numeric equality. Only a completed fixed point is retained,
without shared mutable proof state. Canonicalization to a different trace
rebuilds incoming edges and invalidates the old fixed point. Eviction and a
disabled cache recompute the same proof, never prune a search edge. Tests
compare cold, warm, uncached and metadata-distinct artifacts exactly.

The same exact context memoizes completed flow-effect comparisons, including
negative results, their first failing command and X2 reconvergence counts.
Its key preserves ordered source/target command identities, original and
replacement opcode families, selector register names/indices and released
registers. Placement addresses are absent because the proof never reads
them; final geometry, CFG and runtime selectors are still proved separately.
A trace change invalidates both caches. A disabled effect memo recomputes the
original comparison; differential tests require the identical typed artifact.

### Source-resident entry prologues

For an entry that restores two stored operands, a register-web equality must
refer to the first operand's incoming source, not the destination overwritten
by its copy. The source-resident ABI preserves the older alternatives, but
can omit the whole first recall/store plus the second store when the shared
prologue independently reconstructs the same memory values. Exact finite
images prove both added normalizations total and identity; symbolic execution
compares all registers and error observations. Distinct source epochs and
interior-entry closure are mandatory. Any changed stack/X1/X2 must be proved
unobservable on every later continuation, excluding the rewritten prefix
from its own convergence witnesses. A ROM regression composes web recoloring
and this ABI without changing the typed two-input protocol.

Single-opcode IR classification is lazily memoized per thread from the
original raiser, not duplicated in a handwritten dispatch table. Repeated
helper/continuation analysis avoids allocating an IR vector for every opcode
visit. Exhaustive cold/warm tests compare all 256 default-profile commands.

### Typed resume selector allocation

The coupled family allocator may convert a direct call at a validated
ContinuousResume boundary to the same indirect call identity. This is an
explicit separate option; older allocation lanes retain their original
policy. It never moves/deletes the preceding SingleStepCommand or the prompt.
The existing opcode-effect/X2 proof, exact external-entry and return trace,
selector-writeback proof and final input-boundary proof are all mandatory.
The chosen selector retains an encoded-address equation until layout, rather
than forcing the new entry to occupy its provisional position.

### Mutating memory-cursor webs

An explicitly requested complete-artifact recoloring may move a predecrement
memory selector independently of the indexed bank epochs. Only typed
IndirectRecall/IndirectStore operands in R0..R3 are eligible, with a complete
nonempty bank target set confined to R4..Re. Every bank epoch remains fixed.
The selector domain is intersected with R1..R3, or R0..R3 for a source R0
whose authoritative memory targets exclude R3 (therefore exclude its special
positive-fraction decode). No R1..R3 value is moved into that R0 exception.
Raw/manual/frozen selectors, possible cursor-bank self aliases and unknown
targets remain fixed. Exact reaching definitions, interference, list coloring,
input boundaries and selector-consistent return contexts still authorize the
whole allocation. Reply/input/source equalities are independent demands, not
assertions that their values coincide.

Explicit register-web equality requests may use the existing deterministic,
bounded list-color backtracking after a failed greedy witness (4096 work
units). This composes multiple domain-restricted hardware moves rather than
requiring each one to improve an independent local assignment. Ordinary
copy deletion keeps its historical greedy-only policy. No failed/partial
coloring is emitted; the complete interference and fixed-color equations
are independently checked before the candidate reaches data/layout closure.

A direct reply recall immediately before a validated typed PromptStop may
move with its definition web. The explicit input/output contract supersedes
legacy comment-word hints such as "display"; it does not relax raw/manual
reads or an explicit display-byte/unknown semantic role. Its guarded
definition/use demands and all physical-bank alias/entry obligations remain
part of the same allocation proof. A recolored recall delivers the identical
word to the prompt; this is never a license to change the displayed value.

Shared-helper discovery visits labels in the original sorted order with one
artifact index. The global relocation check is shared lazily, only after a
valid label reaches that check, so duplicate/absent-label diagnostics and
early-stop behavior remain identical. Each candidate still executes its own
full continuation, entry, X2 and return proof; no failed proof is accepted or
search budget changed. Scalar/batch differential tests compare every proof
field, every rejection reason and the first proved candidate.

A typed indirect store with a complete may-target bank set invalidates all
register dependencies and value/shape-memory entries in that set, plus its
mutated selector, rather than destroying unrelated banks. No destination is
assumed to be the actual one and no definite store value is invented for a
may-target. Unknown/empty/unsupported sets keep the original full kill,
including the conservative handling of an Rf-containing set. Tests pin
retained and killed facts, source immutability and both concrete ROM targets.


### Proof-only joint-search materialization

Internal joint-layout finalizer callbacks still refresh all typed annotations,
resolve real bytes and setup, and pass the same static proof gates, but do not
rebuild public size/opportunity/proof reports for every unpublished artifact.
Ranking reads actual cells, runtime CFG cost and setup, never those reports.
The selected incumbent is materialized again with complete public reporting.
Report parsing also rejects details lacking its mandatory literal token before
using regex. Neither change removes search alternatives or changes timeout limits.
The neutral/growing layout compiler+ROM test compares full and proof-only code,
setup, validity and real size, and checks current public reporting on publication.


### Anticipatory contextual copies and fresh-literal load elimination

A neutral complete-artifact alternative may add a destination store beside an
existing value producer, but only if the previous destination word is dead on
every exact caller continuation and numeric entry is already closed. It then
re-runs contextual full-word GVN on the modified graph to remove an original
load/store copy. Both edits retain independent data and rooted CFG/return proofs.
The joint lane composes this alternative with deletion of the remaining load,
not with source-level rewriting or a preferred game/register assignment.

The opt-in stack-producer portfolio also admits a following decimal literal.
A grounded must proof establishes fresh-number lift before the deleted recall
or Enter on every invocation. The equality interpreter starts at the literal
with closed entry, tracks the changed lower stack and X2, and proves all future
observations. Unknown/open input, exposed stack/X1/X2, aliases and exhausted
proofs reject. Historical greedy callers retain their original enumeration.


### Typed direct register-web transport

In the complete-runtime equal-size recoloring lane, a plain direct transfer
is not tied to its old physical home merely because its comment says display
or screen. The validated typed interaction graph, whole def/use interference
proof and relocated later reads are authoritative. Explicit byte-observation
roles, raw/manual accesses, unknown roles, public terminal banks and missing
runtime ownership remain barriers. Guard queries for these additional reads
are appended after the historical query portfolio, not substituted for it.
Independent compiler/ROM tests force two noninterfering producer epochs to
share a home and pin the explicit-observation and missing-environment negatives.


### Owned X2 store transfers

Direct and proved-target indirect stores commit into their already closed,
exclusively owned abstract state. Register invalidation and sequential bank
kills move that object rather than repeatedly cloning its full value/shape
memory. Pre-store X, X2 alias agreement and VP splice are captured before the
new register alias is introduced. Untouched optional fields are retained, not
reconstructed. This changes ownership/copy cost only, not any lattice fact,
selector policy, publication gate, candidate budget or machine-code size.


### Fast-search policy

Fast candidate search is enabled by default. It bounds the late joint
portfolio to two expansions, twelve candidates and depth two; ordinary mode
keeps the established limits. Both modes retain the same growth accounting
and every data, CFG, selector, setup and publication proof.

Fast mode omits additional source-ABI regeneration, but always closes all
already constructed roots and retained checkpoints. It must not bypass
budget-only rescue, finite initializer replacement or final report rebuilding.
Compiler/ROM regressions exercise both modes, stock and 105+7 memory, rejected
tight budgets and unrelated errors. No timeout is raised and no running proof
is cancelled.

### Finite-state proofs across resolved formal calls

A compiler-owned formal address operand is not an opaque command. Finite
Recall/Negate/Store automata can retain caller-specific signs across these calls
using the authoritative physical/formal execution graph and typed input
boundaries. Every transition still checks its exact predecessors and complete
return frames. Mismatched addresses, executable opcode overrides, raw commands,
side entries into a transition, unknown writes and exhausted work reject.
These facts may enable guarded lifetime separation and allocation before
selector/layout closure; they do not themselves change code or waive any
publication proof.

### Sibling-copy allocation affinities

After the historical transitive-origin preferences, unused preference capacity
can propose a common home for two captured copies of the same source register.
The source may have changed between captures: ancestry is only a placement
hint. The complete reaching-definition/interference graph, hardware domains,
typed observations and initializer ownership must validate every allocation.
Context-qualified GVN and selector/layout closure independently decide whether
the new allocation removes executable cells. Raw ancestors are excluded and
overlapping unequal captures remain separate.


### Natural layout: authoritative counter-context traces

Natural-target placement compares the already proved execution graph rather
than reconstructing a second, physically linear interpreter. Trace identities
retain side-counter domains, matched return frames, conditional edge polarity
and resumable-error edges. Logical and official linear locations can still be
relocated; noncanonical contexts with different successor sets never merge.
Transparent bridges stutter only along their independently certified real CFG
edge with unchanged return frames.

A side-space direct operand cannot become an ordinary indirect call just
because both fetch the same first physical command. Its exact counter survives
rebinding and is not erased as an over-window address cache. Ordinary calls in
the same program remain optimizable. ROM regressions cover two synonymous side
entries and alpha-renamed helpers: both ordinary calls shrink, while a forced
side-to-ordinary conversion is rejected and every observed state is preserved.


### Pure-helper identities in selector products

An identity summary belongs to a particular call and its actual straight-line
execution path. Equal physical return addresses and hardware frames do not
identify an invocation in a selector-product graph: different data rows may
share both. Follow the authoritative successor edges through every expected
pure command to its own return. Excluded callers and excluded path states
cannot contribute equality facts from the must-analysis top element. The
ordinary numeric, complete-word and future-observation obligations remain
mandatory before erasing any copied store.

## Nonnegative machine-sign max cuts

The numeric proof carries a separate positive-sign-byte invariant through
squares, same-sign nonnegative additions, copies and complete joins. It does
not turn raw BCD mantissas or zero into an ordinary numeric interval.

A finite coefficient web can cross Kmax without restoring its carrier only
when every reachable encoded row has either the same word or two ordinary
strictly negative spellings. A finite-row/return-context product proves this
condition at each boundary. Unknown or positive rows reject; subsequent
dynamic epochs retain exact equality. A nonnegative result never proves a
nonzero predicate. Budget exhaustion exports no partial sign facts, and
stack, last-X, X2, aliases and layout retain their independent proof gates.

Raw Kmax results do not prove an ordinary stack transfer. A direct-ROM
F-leading counterexample keeps X/Y equal while changing T with the negative
operand. Sign-cut macros therefore invalidate Z/T, last-X and X2 equality
and must prove every such difference dead on all exact continuations. The
legacy opaque-boundary recovery search retains its independent candidate cap.

### Disjoint formal frames and register epochs

The complete-artifact representation lane may retain a direct formal hardware
entry without expanding its shared continuation. Every command executed under
that counter (including wraparound returns) keeps its opcode and physical
address. The component placer freezes the complete affected fallthrough chains
and rejects projected width changes there. Ordinary disjoint components can
move only after exact rooted CFG/return-context transport. Indirect formal
aliases remain unsupported by deferred canonical-selector bindings.

Indirect memory and destructive selector effects are checked against the live
encoded version in each exact context. A scratch use of the same physical
register after a proved equal ordinary overwrite is not an observation of the
old finite epoch. Live, retired and possibly aliased encoded words still reject.
The late materialization lane uses the same exact alias/lifetime facts to
reconsider a pooled constant; temporary code growth and every final selector
word remain independently priced and proved by layout.

### Reference epochs in guarded lifetime proofs

A demand slice starts in the original reference execution. Independently proved
contextual sign/value facts remain usable until its first hypothetically retained
max-select store. A must-join preserves this reference epoch only when every
incoming path still agrees. After divergence, the existing explicit unaffected-
carrier dependency proof is required; a later global fact cannot prove its own
retained guard. The IR, original CFG, real register reads and terminal observations
are unchanged.

Guarded lifetime queries intern the actual guard and literal-entry homes once.
A physical bank uses inline value slots; larger logical namespaces spill without
changing the must-join. Each query clears only the reached scratch rows. Exact
context indices and precomputed fallthroughs retain the same proof transfers,
query order and exhaustion rules.

Literal source-owned setup words are valid entry facts even when their report
retains a source line. This grants no permission to retune that initializer,
replace its ownership or assume it at an external resume. Expression-valued,
symbolic-target and in-program setup reports remain excluded.

### Composable equality-guard progress

OR-only strict-growth certificates accept direct and indirect zero/nonzero
predicates with their authoritative edge polarity. Selector effects and aliases
are still checked independently; a carrier used as its own selector rejects.
X-preserving stores may separate a comparison from its guard. A sign certificate
traces every such predecessor to an actual old-minus-updated subtraction; the
reverse orientation, unknown producer, self-supporting cycle or exhausted proof
cannot establish a negative value. This keeps the same certificate available
after conditional-underflow fusion, without a rewritten or assumed data CFG.

### Finite arithmetic/control observer closure

A delivered finite carrier may keep an existing read-only flow role while its
arithmetic representation changes. Every encoded row must retain its exact
canonical entry counter, complete selector writeback and symbolic destination
equation. A grounded must-analysis proves Recall/Negate/Store normalization on
every rooted path before a control read; equal decimal values with different
memory orders are not interchangeable. Destructive selectors, changed targets,
formal aliases, unknown setup, aliases and exhausted proofs fail closed.

The supported single-A..D raw family at orders -1..-3 has an exact no-shift
word fixed point in the selector model, separately checked against ROM for
both signs. Order -4 remains excluded. Final stack/X1/X2, input, ownership and
geometry proofs are unchanged. The independent compiler/ROM baseline combines
three arithmetic projections with a control read: 39 -> 33 cells; changed-flow
and observed-setup variants reject.

### Contextual transformations around formal frames

Complete-artifact contextual copy, finite-return and pure-return-completion
transactions may analyze direct formal entries under an explicit opt-in. The
unchanged closed selector graph is used when all encoded origins already match
physical positions; pending geometry keeps the deferred graph and its exact
formal contexts. Every emitted transformation still requires its full rooted
execution-relocation certificate, including formal counters, wraparound returns
and return frames. No indirect formal alias or unowned environment is admitted.
A stock-ROM F1 regression shrinks a disjoint copy 130 -> 129 logical cells while
executing only the independently proved official window; removing a prefix that
would move that hardware window remains rejected.

Formal-capable contextual search has an independent portfolio. Historical
contextual calls retain their previous selector-graph policy and their complete
beam/depth allowance. New candidates can replace the incumbent only with a
strictly smaller fully finalized artifact; new neutral states cannot consume
old search slots or displace an equal-size winner.


### Closed return/branch/continuation composition

The complete-artifact search separately prices a bounded atomic combination of
an existing total quantizing return completion, an optional checked neutral
home permutation, complementary branch placement and reopened/reclosed helper
continuations. It uses the existing exact data, X1/X2 and rooted formal-PC
proofs; no expanded instruction is free and no pending selector is published.
The same transaction runs at the late selected-root boundary, even when no
copy remains, so an earlier ABI winner cannot hide a composition discovered
only after final placement. Historical lanes keep their budgets and equal-size
incumbents. An observed returned value, changed formal window, incomplete proof
or unclosed selector rejects the candidate.

### Total readonly return completion

An independent late lane composes an ignored return with an existing readonly
scalar leaf. A demand-driven stack-value domain keeps normal-completion decimal
value shape independently of widened integer enclosures. It is not a canonical
BCD-word or selector certificate, and unknown/manual input stays unknown.

The extra leaf is separately checked for totality over every original caller:
bounded arithmetic uses the ordinary range evaluator; division by a divisor
with magnitude at least one and addition/subtraction of a bounded eight-digit
operand cannot overflow a finite decimal value. Decimal underflow is a value,
not permission to normalize stored words. Unsupported operations, a possible
zero divisor, raw/mutable coefficients and live stack/last-X/decimal-shadow
observations reject. Readonly constants include complete indirect alias and
selector write-back obligations. The control proof admits direct recalls only
as read-only instructions; it does not itself grant numeric totality.

Both completion lanes have independent candidate budgets. Every candidate still
closes branch polarity, data/address constants, exact formal counters and return
frames in the same final layout; a local deletion is not a published saving.


### Independent stable-tail placement and official selector domains

The complete-artifact over-budget finalizer preserves the historical search and
also prices each existing stable R7-Re indirect tail independently. A geometrically
impossible stitch must not veto another stitch. The existing natural-target proof
rechecks placement, selector/data uses and writeback, numeric-entry closure, X2,
rooted traces, external entries and return frames. Descriptive cell origins and
unreferenced labels are not executable-entry permissions: real references, manual
anchors, raw commands and semantic roles remain barriers. Fitting-profile budgets
and incumbents are unchanged.

Address-only preloads targeting physical 100 through the model's official last
cell use the shared proved BCD selector encoder, not decimal source text. A preload's
placement domain widens past 99 only after its own data/writeback certificate.
Runtime decimal charges retain their independent two-digit bound. Stock memory
remains 105 cells; expanded memory requires the separately selected mk61s model.

Compiler/ROM fixtures cover conflicting stitches, fixed destinations, protected
labels, raw jumps, exhausted placement, repeated calls and generated A1-to-A0 setup,
including full data/stack/X1 and decimal-entry-shadow observations.


### Edge-qualified total return completion

A separately bounded complete-artifact lane may redirect an ignored direct
conditional return edge through an existing total readonly leaf ending at the
same plain return. The other invocations of that return keep their original
value contract: a caller that needs the leaf's result must not block an unrelated
ignored edge, nor inherit its permission to change stack/X1/X2.

The independent control certificate names each redirected conditional explicitly.
It rejects duplicate/nonconditional sources, operand or external entries, changed
formal counters, incomplete bodies and unmatched return frames. The data proof
checks every selected caller domain, arithmetic totality, readonly aliases,
numeric-entry closure and all later observations of the changed stack/shadows.
This is not permission to skip errors or to treat private values as equal.

The local retarget is size-neutral. Its independent lane closes stable-tail,
selector and placement transactions to a strictly decreasing fixed point. Every
fold retains the complete final-artifact proof; no local delta is published.
The historical lifetime/value representation portfolio remains independent and
is not recursively replayed for each neutral candidate. No source name,
particular formula, game or hand-selected target address participates.

Aspirational reduction goals are not regression baselines. They are excluded by
default and registered with the optimization-goal label only when
MKPRO_ENABLE_OPTIMIZATION_GOALS is ON. The exact achieved-size and compiler/ROM
checks stay in the ordinary suite; enabling a goal does not change its threshold.

### Finite-argument proof before parameter elision

The closed alternating-argument transformation first runs before parameter-state
elision and interprocedural rewriting. Its finite state and transition proof must
not disappear merely because another representation was selected first. A later
attempt remains for newly exposed literal calls; converted rules have no formal
parameter, so the transformation is idempotent. Odd, nonalternating, independently
entered and parameter-mutating call patterns retain their original lowering.
Normal allocation, selector, final layout and observation proofs remain required.

For an oversized complete root, bounded search also retains one independently
regenerated finite-argument ABI with a fresh logical interference graph. Prior
physical preferences, if any, are repaired and then reverified as hard assignments;
sharing certificates are never transferred to the changed source. This root may
compose with value representation, selector allocation and layout before final
size comparison. Other ABI regeneration modes remain exhaustive-search work.

The zero-path R3 underflow sentinel constructor records its exact indirect-memory
target R3 in IR metadata. This follows from its proved zero seed and self-read
semantics; it is not inferred from a comment or from an arbitrary D3 instruction.
IR/machine round trips preserve the fact. Removing it must still make the
authoritative CFG proof fail closed, rather than silently admitting unknown memory.

## Canonical literal/store elision with joint placement

A fresh one-digit literal before a direct store can be omitted when every exact
caller already has the same canonical 1..9 machine word in X. Completed ordinary
addition, subtraction, multiplication and division can certify this word shape;
numeric range equality alone, raw words, zero and open digit entry cannot.
The retained store closes numeric entry, not the hidden X2 word. Every
continuation must kill all removed Y/Z/T lift and X2 differences before
observation, with physical last-X unchanged. An
independent, separately typed rooted control certificate checks the retained
store, fetched operands, external entries and every saved return continuation.
The historical recall/Enter erasure certificate is not widened.

A separate bounded lane reopens a certified shared tail before erasure and then
solves complete selector-family allocation and projected layout together. It
retains all original preload/data bindings, charges expansion to the immutable
root, preserves the older search budgets and publishes only a smaller fully
closed result. A local saving may otherwise disappear in placement padding.
Compiler/ROM tests cover all callers, live stack differences, unknown/raw/open
entry negatives and 108 word-sensitive arithmetic/literal comparisons.

An explicit Enter prefix supplies a separate fresh-but-no-lift literal boundary:
an unsigned integer of at most eight digits replaces X without shifting Y/Z/T.
Fractions, exponent edits, signed-zero and overlong entries stay outside this
certificate. The range proof checks every
exact immediate predecessor rather than interpreting any false lift flag as
permission. Compiler/ROM positives keep this Enter prefix and explicitly read
physical last-X; open-entry and observed-stack counterexamples remain negative.

## Addressed return pooling with selector placement

An independently addressed plain `V/O` may share another identical return.
This is a many-to-one command relocation, not a return-stack approximation:
the authoritative rooted proof checks every labelled branch, nested frame,
external entry and formal counter. Fallthrough, saved continuations, raw code
and return observations remain barriers. No stack, X1/X2 or memory operation
is changed by pooling.

The removed return's labels move to the retained command, while their existing
selector equations remain obligations. The complete-artifact solver then prices
the new component order and every delivered selector word. In particular, a
zero-underflow conditional return can reuse an existing return at its required
address instead of reserving a separate copy there. The original unpooled
candidate remains available, and only a smaller fully closed result is exported.

Exhaustive candidate search also preserves the independently completed bounded
root. The two searches have different admission orders, so a larger beam is
not assumed to contain the bounded winner. Completed roots compete only under
the same delivered memory model, setup contract and budget; no lowering flags
or address proofs are transplanted. Cell count remains primary, runtime cost
breaks equal-size ties, and JSON/explain records both roots and the selection.
Explicitly disabled or pinned lowering searches do not gain an automatic root.

### Inverse ordering and return-constrained reduction placement

An atomic continuation search may reopen a certified implicit data/address
literal before reopening shared code. Each inverse is proved in its own input
geometry: moving a callback first must not turn a historical literal certificate
into permission to reopen it later. The expanded intermediate roots are private;
only a smaller, fully rebound artifact can leave the transaction.

A pinned conditional return supplies affine entry-address candidates through
the exact offsets of its fallthrough component. These candidates may revisit
an earlier order-only reduction translation, but require a fresh relational
proof of the complete permitted interval, rounding bands, ties and future
observations. No earlier optimization report substitutes for that proof.

During deferred literal preparation, typed callback identity selects the current
command for the data proof, independently of the still-unbound encoded origin.
This does not discharge the final address equation: after coalescing, command
address, encoded word, literal value, complete caller family, stack/X1/X2 and
rooted return flow must all agree under the strict final checker.

Completed contextual-composition searches are memoized in a bounded,
thread-local cache. Keys retain the exact typed artifact, preload words,
optimization history and frozen machine proof/search context, including model,
input contract, physical reservations and actual exploration policy. Only the
audited source-generation switches described above are projected out. Empty
results and complete winning frontiers are reusable; in-progress and exceptional
searches are never entries. A cache hit changes neither proof obligations nor
candidate budgets.

### Parametric order-only literals in joint layout

The complete-artifact lane can retain an order-only reduction seed as a proved
interval rather than enumerate and freeze a scalar before placement. The
existing relational theorem proves that entire interval on the complete source
and runtime environment, including exponent bands, ties and later observations.
An earlier rebasing annotation supplies no permission: its domain is proved
again. A certified implicit literal is reopened before moving callbacks.

The same layout problem intersects that interval with the callback codec and
all fixed word, return and side-counter equations. Only after choosing the
minimum-cell placement does it bind the literal to the selected command address.
The strict final family proof then checks the chosen value, all encoded charges,
actual command identity and stack/return obligations. Speculative expanded roots
and unbound domains are never executable outputs. The historical enumerative
lane remains independent, including its budgets and tie order.

Stack-equality queries borrow the immutable conservative execution graph when
no selector refinement is requested, and cache opcode classification only by
the complete opcode whose synthetic operand is unchanged. Matched-caller literal
queries run before their conservative fallback. Both proof alternatives and
their full work limits remain available; no proof or search budget is reduced.

A neutral copy/layout edge retains the already validated symbolic machine view,
including generated identities for numeric indirect destinations. It must not
restore the delivered numeric operands when no copy was selected: that would
silently drop the whole representation before allocation. This normalization
preserves every executable byte, formal counter and initializer owner; operand
cells, missing commands and unresolved labels remain invalid destinations.

The separate preloaded sign-orbit lane checks for its mandatory adjacent
recall/negate/store transition before constructing any context graph. The
predicate is the same necessary transition shape used by its existing theorem;
absence cannot remove a valid candidate. Unit-producer and nonnegative-maximum
lanes bypass this gate and retain their own discovery and proof budgets.

## Closed coefficient values and implicit data/address continuations

A closed recall/negate/store carrier can supply exact ordinary numeric values
at its uses, including the union of both phases. The proof starts from delivered
initializers and checks every alias, side entry, typed resume and return frame.
Initial, unwritten words remain separate from normalized transition words;
each possible stable indirect access must preserve the appropriate complete
word. Numeric equality never certifies canonical source-memory or raw selector
shape. Exhausted optional precision exports no partial facts.

Direct recall normalizes ordinary fractions in X without changing source memory.
Rational and decimal enclosures project strict fractional signs exactly, and
proved recall/sign edits retain ordinary-value closure after range widening.
These facts let existing order-only reduction proofs choose private accumulator
origins together with selector placement, rather than freezing an early origin.

An already shared argument/address entry may be reopened only by the inverse
complete-family data-literal theorem. Every candidate must repay the temporary
literal and close the final data/address, stack, X1/X2 and return obligations.
Literal pooling preserves the historical high-register preference but can use
a genuinely vacant R0-R6 home after the same full alias and Main-setup proofs.
Only the independently finalized complete artifact competes by cell count.


## Order-only reduction translation

A private accumulator may change its integer seed only when a relational
post-layout proof closes every use. The first implementation keeps old and
new accumulators strictly inside the same positive two-digit exponent band
through every addition. Translation then preserves the eight-significant-digit
rounding grid; equal-offset subtraction cancels exactly, positive ordinary
Kmax preserves order/ties, and negative equal sentinels remain dominated.
Crossing 10 or 100, zero-sensitive maximum inputs, unknown consumers, selector
uses, external literal-interior entries and observable stack/X1/X2 differences
reject. Equal numeric endpoints do not certify integral values or BCD words.

The independent fixed-point enclosure uses checked portable 128-bit arithmetic,
outward division and conservative decimal rounding. It is not the exact
quantized lattice. Growing recurrences widen to unknown. A finite OR-growth
resource may bound the analysis product graph; exact origin IDs transport
source sign facts and join results back without exporting private product IDs.

The CLI flag `--ordinary-decimal-input` (API:
`CompileOptions::ordinary_decimal_keyboard_input`) is an explicit opt-in
runtime contract: fresh X at validated typed keyboard phases is an ordinary
decimal, with no assumed sign, magnitude, integrality or coordinate range.
Without it `entered()` remains unknown, including raw BCD/supernumbers.
The flag does not change program source or emitted input commands. Untyped
manual interaction does not inherit the contract. Results under this contract
must be reported separately from unrestricted compilation.

The translation family competes with data/address literal coalescing in a
separate final-layout lane, not in the historical optimization beam. Only a
smaller, fully rebound artifact that passes the existing final CFG/selector/
return-context gates may replace the incumbent. JSON/explain records the seed
change and whether the decimal-input contract was required. There is no source
name, game, coordinate formula or fixed replacement constant recognizer.

### Deferred indirect conditional arm exchange

A complementary condition through an immutable R7..Re word may exchange its
fallthrough suffix with a separately closed target component, without adding a
cell. This is a topology alternative, not a locally profitable optimization.
It participates in the representation/allocation/layout transaction; unchanged
candidates and the existing direct-condition search keep their own budgets.

The first family requires a single flow consumer, an exact delivered word,
unchanged selector write-back and a separately certified movable data projection.
Raw instructions, mutating low registers, short/dark entry counters, unclosed
arms, competing consumers and observable exact-word changes reject. A new label
carries the OLD encoded origin, never its tentative physical position. Final
layout must rebind it and recheck the complete hardware CFG and entry protocol.

The control certificate checks complementary opcode families, both labelled
edges, all rooted invocation/return contexts and canonical entry counters. The
indirect pair preserves stack/X1/X2 on both outcomes; direct F-condition X2
convergence remains a separate, unchanged requirement. ROM tests exercise both
signs, zero, fractional and raw BCD words, nested calls, hidden-state observation
and stale/aliased/observed selector negatives. Neutral alternatives are not
reported as code-size savings.


### Context-qualified lazy projection and nullable callback completion

A shared helper may take an argument from its existing memory home instead of
materializing it through caller recall, callee swap and store. Fallthrough and
saved-return entries retain the store; bypassing callers independently prove
the supplied memory view. This is either exact canonical-word equality or a
closed ordinary positive-integral recall/FL epoch relation. The latter permits
the hardware's denormalized counter representation only while all observations
normalize it or perform a matching FL step, up to a retained overwrite. Raw or
fractional counters, indirect aliases and physical-word observations reject.

A carrier may remain unprojected only in definition epochs whose observations
apply the same projection. Source-unit reaching definitions and packed-word sign
proofs identify eligible sign epochs. Callers with ordinary observations retain
normalization; eligible recalls decode locally. Independent universal proofs
cover every changed stack slot, physical last-X and entry shadow. A removed
projection is a barrier, never a circular convergence witness.

A canonical zero equality edge may enter a bounded readonly callback traversal
with a private null selector and a plain return at physical 00. Added arithmetic
is proved total over every original caller domain, calls remain balanced and
within hardware depth, and the changed private selector is dead before future
reads. Demanded memory-value queries use the existing numeric fixed point on
the unchanged CFG; fractions, unknown input and raw words keep their distinct
contracts. There is no sampling, coordinate restriction or game recognizer.

Both proofs use one original graph and disjoint data effects. Projection, null
completion, literal coalescing, ABI and placement are priced as one bounded
transaction. A semantic zero entry requires fresh normalized subtraction, a
just-stored low selector, the labelled equality edge and a stack continuation
proof. Publication rechecks address 99, data/address equality, frozen formal
contexts, actual callback words and return boundaries. Only a genuinely smaller
fully finalized program can replace the ordinary incumbent.

The explicit ordinary-decimal keyboard contract is part of compile-cache
identity and must reach completed-root continuation proofs. Refining an
unrestricted artifact under that requested contract is admissible; reusing a
contract-dependent artifact for unrestricted input is not. The public contract
path prices compound ABI/projection/callback/layout edges on the artifact
produced by its initial transformation, rather than terminating after that
first locally profitable edge. Regression coverage compiles the unchanged
4x4 source through the public API and checks both contract cache directions.

Final callee-hole validation re-derives semantic-zero charges from the delivered
CFG, rather than accepting the layout report. It checks the physical 99 entry,
the actual plain return at 00 and canonical stable-selector callbacks. Ordinary
entry aliases keep their historical annotation path; a new zero leaf is added
only after this fresh proof. Matching text or a conservative target annotation
alone does not create a new dispatch mode.

Finite-argument promotion may compete jointly with source-level constant
rematerialization before register coloring. Delivered initializer provenance
can demand that alternative even after the old initializer became an address.
The alternative must carry both existing transformation proofs and a freshly
verified interference graph; retired provenance is not permission to borrow its
former physical register. The owning ABI of the winning complete artifact is
preserved in subsequent continuations. Unknown manual input without the
ordinary-decimal contract does not enter this additional completion lane.

The same zero-underflow rematerialization now accepts the ordinary emitted
decimal literal as well as an immutable constant recall. A candidate source
root can omit that literal from its preload pool before coloring, without
reserving the retired slot. Every literal command needs exclusive same-frame
entry, the source word needs a normalized-zero certificate, and the fixed
destination word is ROM-checked. The literal's different stack lift, physical
last-X and entry shadow require a separate universal continuation proof;
rewritten commands are barriers, not convergence witnesses. Typed zero guesses,
interior entries, live hidden state and unclosed formal geometry reject. The
compiler supplies the unchanged authoritative CFG and exact indirect aliases
to both forms, rather than guessing that an indexed store cannot touch a pool.

The added source root also retains an independent compact allocation without
freezing the old instruction classes. Its fresh colors regenerate source
lowering, including destructive low selectors and their explicit high-register
alternatives; final instruction-class, alias, loop and initializer checks run
again on the emitted program. The class-preserving source root is retained,
and only complete final-cell pricing can select the regenerated alternative.


The ordinary-decimal compilation first completes the unrestricted optimizer
portfolio unchanged. The new contract is applied to that retained winner at
the complete-artifact boundary: a certified sharing inverse, seed translation,
literal coalescing and final placement form one atomic edge. Intermediate
seeds never rerun the whole lowering/finalization portfolio, and the original
winner remains available if every new edge is rejected. Publication requires
strict size improvement, the owning lowering options and the existing final
static gate; local seed or padding savings alone are not a result.

Additional decimal enclosures and protected preload invariants belong only to
`prove_post_layout_bounded_stack_numeric_values`. The older scalar/stack range
APIs keep their conservative alias and rounding contracts. A read-only high
register invariant requires preservation of the complete preload machine word
through indirect writeback, not merely equality of its numeric value.

The complete-source regression for [4x4](../examples/tic-tac-toe-4x4.mkpro)
now fits 105 stock cells with the explicit ordinary-decimal contract.
This is not a bound for unrestricted keyboard input.

Independent scalar copies inside a guarded arm have distinct destinations
and no destination occurs as a source. The readback order seeds allocation.
Each adjacent exchange gets an independent allocation and final layout
trial. The search visits one pair per arm per round, preferring clustered
reads and different readback priorities. It does not truncate by source
order or form a Cartesian product. Only strictly smaller, proof-valid
results can displace the incumbent.
Dependent transfers and calculations keep their order.

A terminal observation may be deferred through a private temporary, a
pure unary return or a single-use terminal continuation. A scalar with a
unique guarded definition carries its actual seed. An explicit one-based
residue expression must prove the same signed and rounded lattice as the
emitted quantizer. Reparse the projected source and require equality with
the tree minus only the proved slice. A projection is never deliverable.

Discharge the obligation at the typed stop reached by a bare return. Track
all four stack lanes and use matched execution states to prove the guarded
copy, the preserved value reaching the branch, and the distinct framed retry.
No physical order of copy instructions or fixed prompt address is required.

For a checked bitmap update and an admitted update, find the reaching
snapshot and union from the comparison, not from statement offsets. Cross
only independent scalar transfers. A shared procedure may have zero or
more arguments; evaluating them before the guard must be inert and must
not read either changed operand. Each membership test starts a new set of
component origins. Kill overwritten copies, intersect origins at joins and
invalidate the witness on a bitmap write. A saved mask must be derived
from one complete admission, never two successful tests in different turns.

Trace the displayed value back from every reaching register definition,
through the actual return frame to the normalized operand. Direct and
stable indirect calls may use different helpers with the same signed
residue and stack certificate. The decimal lattice includes all coarser
rounded fractions as well as exact ones. A typed, possibly rounded input
does not by itself certify an integral coordinate.

A shared four-lane value graph numbers register versions and arithmetic
results, including stores followed by reloads. Keep each rounding point
distinct. Check the memory effects and remaining stack lanes separately
from the desired result expression.

For rounded indexed updates, trace the exponential, the charged factor and
the bank operand to the subtraction. Independently prove the union reaching
both stores and the comparison using the progress witness. Operand exchange
is allowed for a product or equality, never for a debit. The ordinary input,
bank, growth and rounding proofs remain mandatory.

The domain of a normalized value is 1 through its actual width, only when
the quotient and intermediate values are proved exact for every input.
Packed scores use a center supplied by the program; there is no implicit
numeric parameter in a lowering context.

The rounded phase-tail pass checks straight-line arithmetic by value.
It evaluates the signed fractional residues of integer division on both
the exact and rounded decimal lattices, including zero, and checks the
stack lanes at return. For a private carry, interval bounds suffice;
a duplicated operand can prove a square, but equal ranges alone cannot.
An unsupported operation, unknown read or external entry rejects the proof.

When a call shrinks, the change in cell positions can also displace other
indirect entries. Rebind stable, unmodified preload words together using
their original meaning and the new label positions. Keep counter-sensitive
side entries and runtime charges fixed. Reconstruct the inverse image and
recheck the final control flow before ranking candidates. A tie in main
cells is not enough to discard an alternative before pricing its installer.

Source intervals travel with the relational accumulator through copies and
maximum joins; a scalar join with the unrelated negative sentinel cannot
erase their positive-band invariant. Context-specific indirect memory targets
may be refined only from independently proved selector word classes and must
remain members of the authoritative alias set. Equal self-selectors retain
their real pre-mutation/writeback order, including zero underflow.

Read-only high-register preloads may supply numeric facts during deferred
placement only after every direct/aliased writer has been excluded and every
selector access preserves the complete literal word. Numerically equal decimal
and scientific spellings are not interchangeable. The certificate does not
manufacture a canonical memory or integer-selector class. Input-domain options
participate in candidate/result caches and final-layout fingerprints; the
explicit contract is also declared in JSON/explain before any reduction wins.

### Formal-safe joint copy transport

For over-budget artifacts with formal call operands, an independent complete
lane composes contextual copy transport, epoch allocation, finite representation
and literal pooling. It supplies the existing command-origin and rooted-return
relocation proof at admission and retains the historical lane unchanged. Neither
formal addressing nor private terminal registers are inferred from game identity.
The lane is demand-limited to internal programs or an explicit ordinary-decimal
keyboard contract. It does not change any stop's observation contract. A neutral
formal-capable root may also enter the bounded allocation/layout portfolio,
but only after the same exact command-identity normalization and rooted control
checks; an absent copy rewrite supplies no value or lifetime assumption.

Formal footprints distinguish the encoded counter from its physical projection.
A canonical `00..A4` counter is ordinary execution, not a side-space alias.
The independent complete-artifact lane freezes noncanonical contexts while
retaining every encoded canonical entry as a hard physical-address equation;
ordinary continuations remain available to joint representation/layout.
Legacy clients retain their stronger whole-frame freeze and its negative tests.
The same predicate is used by finite-state encoding and component placement,
with target-model-specific treatment of A5..B1. Full delivered CFG/return
relocation remains mandatory; no frozen side trace may change width.

### Closed numeric domains through joint placement

A proved preloaded raw sign orbit may carry an immutable producer-owned numeric
layout certificate. This is not a source role or an arithmetic-rewrite permit.
Before admitting opaque bytes, placement freshly checks the complete delivered
initializer owners, every carrier read/write and indirect alias, all raw
commands, the normalized-power product inputs, and the exact model/input
contract. Only the already-certified negation, sign-decoding and right-product
language is admitted. New raw operations or changed owned words invalidate it.
Unrelated, separately proved ordinary literal pools may coexist with the orbit.
The ordinary scalar optimizer still treats these instructions as barriers.

The joint search also retains an independent fair product of hardware cursor
affinities, self-indexed reload/copy homes and connected later-definition
epochs. These are requests, not value equalities; the existing complete web,
alias, input and hardware proofs remain mandatory. Historical requests and
budgets are unchanged. A separate late encoding lane rechecks finite states
after allocation, copy cleanup and literal pooling, then closes all selector,
formal-footprint, CFG and return constraints together. No game identities,
fixed source formulas or hand-picked codewords are recognized.

### Equal-width allocation before formal layout closure

Complete-artifact joint search may recolor reaching-definition webs while stable
indirect selector words still name their original command identities. This mode
is separate from ordinary copy deletion and is opt-in: it requires the runtime
preload owner, all selector-origin equations, and the authoritative control-flow
options. Direct formal counters retain their exact PC and return-frame contexts.
The selected execution graphs before and after recoloring must be identical;
executed noncanonical opcode/operand bytes may not change. Raw operations and
incomplete owners remain barriers. No command is removed or moved by allocation.
The final layout must independently close every selector word and formal entry
address before the candidate can compete on complete program size.

### Operand identity and preload provenance during joint search

For a non-opaque numeric operand with an explicit formal byte, the hardware
counter is authoritative. Before introducing a symbolic command label, normalize
its stale numeric presentation to that byte's physical projection in the owning
memory model. Keep the byte, including its dark/side entry mode, unchanged.
An over-window logical target with a discarded ordinary resolver cache remains
in the separate unplaced address space. Symbolic targets and opaque operands
retain their existing contracts.

A preload's `setup_source_line` is diagnostic provenance, not a runtime effect.
It does not make a delivered literal dynamic. Program-time setup, symbolic setup
targets and actual setup expressions remain barriers. Reclaiming an old physical
home still requires complete entry liveness, unchanged owner/value provenance,
and independent stack/X1/X2 nonobservation; a source line alone must neither
forbid nor authorize that transformation.

### Vacant selectors after final allocation

The vacant-selector-component-layout pass makes a proved unused stable register
a candidate address carrier. The temporary seed is not an executable preload:
close it against the final target identity and retain the original artifact if
the complete layout does not shrink. Preserved noncanonical direct targets
constrain placement before the search chooses a component order.

The expanded memory profile can also move direct-only data to Rf and give the
vacant ordinary home to a selector. A read-only word with separate data and
address uses can split only if every original indirect writeback preserves its
full machine word. Rf never serves as a selector. Register ownership, reserved
homes, executable operands, all indirect memory aliases, exact return contexts,
and the setup stack are checked independently. Neutral layouts can enable
another pass, but do not displace the independently proved incumbent.

### Finite coefficients that also supply a selector charge

An exactly sign-toggled finite carrier can store a signed decimal word whose
fractional view is the existing product coefficient. Its integer component is
synthesized from a typed two-digit destination. The transition copies the new
word to an address-only stable selector, omitting the separate digits. The
coefficient itself is never subjected to indirect writeback.

Both signs and the complete repeated selector writeback orbit must denote the
same placed command. Direct data observations, memory aliases, side entries
into the transition, or live differences in stack and last-X prevent the
rewrite. The compiler can retain a shared selector store entered by unchanged
predecessors. Publication revalidates the coefficient owner and the address
equation on the final artifact; loss of the charge or movement of its target
without a new certificate is a rejection.

Literal-seeded and computed finite carrier webs can synthesize a shorter
decoder for a complete right product whose coefficient is projected through
`K sign` and ordinary decimal arithmetic. The proof compares the entire
finite coefficient table and retains the multiplication itself, including its
rounding order. `K sign` transports grounded sign facts across exact caller
contexts; it cannot ground a sign, preserve the complete input word, or act
as a transparent command in the subtraction-orientation proof.

### Padding and official selector addresses

For a setup preload used only as a stable jump/call address, the joint layout
search compares a padded decimal placement with a smaller placement that uses
the model's remaining official addresses (A0 through A4 on the stock MK-61).
A strict size limit applies to the final placement, not just to the first
decimal solution. An unpadded winner does not trigger another search. Runtime
two-digit selector charges still stop at 99; observable data words still need
their own value-preservation proof. A shorter placement that fails the final
binding or control-flow checks cannot displace a valid decimal placement.

### Choosing where to compute a sign

A shared callee need not keep an entire physical register in one representation.
The compiler prices a single sign at an argument store against signs at individual
callers and reads. A later store starts a different lifetime: a fractional score
read from the same register must remain fractional. To move a sign to a producer,
the compiler checks entry into each removed pair, then proves the inverse on the
candidate's matched return graph. The inverse must recover exactly the same call
sites and reads, including the stack, last-X and decimal-entry obligations.
Only a smaller final placement wins; an instruction saved before a fixed address
is not necessarily a cell saved in the published program.

A normalized subtraction has a canonical zero on the equality edge. When the
edge feeds a stable selector store, that particular invocation can call address
00 without also calling the nonzero alternatives of a different invocation.
This is inferred from actual instructions, not from an annotation or a numeric
zero read from an arbitrary machine word. Side entries, raw instructions and
the opposite branch supply no such evidence. Deferred placements still have
to rebind every actual target and preserve the return frames.

### Trading a flow register for an exact decimal constant

Three uses of a two-digit literal can save two cells even when every register
already has a job: expanding one stable indirect call to a direct call costs
one operand, while recalling the literal saves one cell per use.
`selector-literal-rental` prices that exchange on the final layout. It keeps
the original arithmetic, including its rounding, rather than replacing a
division by a purportedly equivalent exponent shift.

Only a complete, private address family can be retired. A direct or indexed
data observer, unknown alias, protected setup input, or unproved control
effect rules the home out. Every pooled use must start a fresh number with
the same stack lift, and its continuation must reconcile entry mode and X2.
Source preload provenance stays intact. If a shared helper is opened to make
the exchange possible, its formal counters and return paths must close again.

### Guarding a selected payload instead of its maximum

A maximum and its associated payload can exchange private registers when the
empty marker is negative, every accepted payload is positive, and the first
candidate strictly dominates both initial values. After selection, testing
the payload distinguishes an empty reduction and leaves the result in X.
The losing arm must preserve the previous winner. The proof follows every
setup, branch and return until both old register values and all differing
stack slots are dead; testing a coordinate by name is not a rule.

The layout search prices this choice together with sign projection, condition
inversion and allocation of exact literals and stable flow selectors. A
selector store may move ahead of a conditional only if the other path kills
it before use. The normalized zero, physical landing, empty return, numeric
uses of relocated charges and complete final setup are independent obligations.
Only savings in the resolved listing count.
