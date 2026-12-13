# Pending Optimizer

This directory is only for MK-Pro sources that compile through the normal
pipeline but still exceed the MK-61 105-cell window.

The pending sources below compile normally but still need generic optimizer
work before they fit. Previously pending examples that now fit were moved back
to the top-level `examples/` directory; keep their old optimization notes out
of this file.

Treat each file as an optimizer/lowering-size bug. Do not replace it
with a raw listing: the goal is to make the high-level source fit.

## Current Target

| File | Current | Target | Gap | Status |
| --- | ---: | ---: | ---: | --- |
| `tic-tac-toe-4x4.mkpro` | 114 | 105 | +9 | pending optimizer; both openings in one listing, 89-cell setup, ordinary decimal keyboard input |
| `nekromant.mkpro` | 138 | 105 | +33 | pending optimizer; +3 after correctness fixes |
| `podvodnaya-lodka-lazarev.mkpro` | 246 | 105 | +141 | pending optimizer; continuous symbolic display |

The `Current` number is the local `--analysis` size. Strict `mk-pro compile`
mode may reject over-window programs earlier than the analysis path.

The 4x4 size baseline uses the game's documented keyboard input: ordinary
decimal numbers, without narrowing the sign, magnitude or integrality of
those numbers. Run it from the repository root with:

```sh
mk-pro compile examples/pending-optimizer/tic-tac-toe-4x4.mkpro \
  --analysis --budget 112 --ordinary-decimal-input --out json
```

The budget selects the measured search configuration; it does not add
hardware cells. Both openings now share a 117-cell main listing on the stock
profile, without Rf. The separate 91-cell setup reads X (0: human first, 4: calculator
first). The size regression runs both installations on ROM against the original
opening states. The main listing is still 12 cells over the stock MK-61 window.
The expanded-profile search also returns 117, five cells over its 112-cell
window. The separate unrestricted-keyboard regression measures 122 stock cells.

Both 4x4 openings use the same setup and main listings. Before running the
generated setup, enter `0` in display register X to play first, or `4` to
let the calculator play first. The setup installs the empty board or the
position after the original's deterministic opening at (4, 4), respectively.
Load the main listing and start with `В/О С/П`. It shows the opening and
accepts the next human move with `X ПП Y С/П` in either case.

## Regression checks and optimization goals

Exact size baselines record achieved results, not desired future reductions.
The ordinary-decimal 4x4 listing now reaches 115 cells with both openings.
The separate contextual-search goal keeps its own input contract and threshold
outside the default regression suite. The final target remains 105 cells.
To register and run the separate goal explicitly:

```sh
cmake -S . -B build/native -DMKPRO_ENABLE_OPTIMIZATION_GOALS=ON
cmake --build build/native --target mkpro_contextual_copy_transport_tests
ctest --test-dir build/native -L optimization-goal --output-on-failure
```

Set `MKPRO_ENABLE_OPTIMIZATION_GOALS=OFF` for the ordinary full regression suite.
Compiler/ROM correctness tests and all exact size baselines remain enabled.

The earlier 4x4 reduction from 137 to 136 uses the general entry-aware
conditional-branch proof: a fresh literal after a proved call/store boundary
can erase a hidden X2 difference, including across component boundaries.
The natural-target solver can therefore consider more one-cell indirect
branches without changing the source or weakening the final CFG/stack proofs.
See [the proof contract](../../docs/entry-aware-selector-branches.md).

The earlier reduction from 136 to 135 lets natural-target layout fold a tail
jump carrying only descriptive call-provenance annotations into fallthrough.
Address-binding and proof-sensitive annotations still block that rewrite;
the final CFG, selector, return-stack, data-stack and X2 proofs remain mandatory.
The accompanying continuation proof follows compiler-typed manual input across
resumes instead of treating every prompt as an unconditional full-stack barrier.
It does not assume that the user necessarily enters a new number or that deeper
stack slots are dead. Unrelated synthetic compiler/ROM tests cover both accepted
and rejected cases. At that stage the remaining gap was 30 cells.
See [typed continuations and tail provenance](../../docs/typed-interaction-continuations.md).

The earlier reduction from 135 to 134 uses joint whole-family selector
allocation. Complete indirect-flow families can exchange carriers or become
direct flows before another group reuses the freed register. Their encoded
word origins remain separate from provisional target positions; allocation,
region splits and projected continuation sharing can then close in one layout.
Every borrowed cell counts against the immutable search root's growth budget.
The source was unchanged; at that stage the remaining gap was 29 cells.
See [joint representation search](../../docs/joint-representation-search.md).

The current reduction from 134 to 133 fills unused joint-allocation slots with
fair products of independently proved representations. Common-processor
factoring and selector-seed projection can now meet a neutral branch inversion
before whole-family allocation and projected tail sharing close together.
The old search prefix, work/growth budgets and final selector/stack/return
proofs are unchanged. No source edit or game recognizer is involved; the
stock MK-61 gap is now 28 cells.

The reduction from 133 to 132 composes available-definition web liveness with
selector-consistent callback paths and typed input-store transport. Copy
coalescing runs after representation and whole-family allocation, before the
same final selector/region/tail closure. No input phase is erased, and the
unchanged source still has a 27-cell gap to the stock MK-61 limit.
See [available definition webs](../../docs/joint-representation-search.md#available-definition-webs-inside-deferred-layout).

The reduction from 132 to 130 removes stack producers whose values, stack lifts
and hidden X2 differences die across all exact call/return continuations.
The erasure transaction also regenerates setup code when a proved selector
preload changes, instead of rejecting a valid rebind or retaining stale setup
addresses. The high-level source and unrestricted two-phase input are unchanged.
See [dead stack producers](../../docs/joint-representation-search.md#dead-stack-producers-and-setup-rebinding).

The high-level Lazarev submarine port uses `preview(frame(...))` for its live
indicator and `random(min, max, seed)` for explicit generator input. Its separate
setup program takes 46 cells. The 246-cell main program is not loadable on a
standard MK-61 yet; the original 105-cell listing and Russian game instructions
remain in `games/simulation/podvodnaya-lodka-lazarev-recon.*`.

The earlier 125-cell 4x4 and 133-cell Nekromant results are invalidated by
correctness fixes: logical over-window operands must not be decoded from
analysis placeholder bytes, and every reachable empty-return continuation
must retain its physical address. Relayout refreshes derived selector facts
and ordinary symbolic address caches; continuation proofs track physical X1
and X2, including nested calls and manual resumes. An unused empty-return
policy no longer pins an unrelated command identity.

An earlier 129-cell 4x4 included full finalization of helper ABI candidates,
stable-selector release through proved empty-stack loop returns, and a final
dead-store erasure with representable companion-selector placement.
The earlier 135-cell Nekromant additionally benefited from scalar-delta lowering without
an artificial unit multiplication. Historical measurements below do not
supersede the current table and do not establish that either program fits yet.

The earlier 141/138-cell snapshots retain indirect-selector writeback and its
effects on aliases, stack/X2, and subsequent control flow. Deleting a memory
operation now requires the selector writeback to be dead as well as the
loaded/stored value. The exact baselines record these correctness costs; they
do not mean either pending source fits. All 31 ordinary examples remain within
the standard 105-cell limit, enforced separately from regenerated snapshots.

## Historical Optimization Notes

The measurements below describe earlier intermediate artifacts and proof
models. They explain the techniques, not the current sizes in the table.
Corrections can invalidate a formerly smaller artifact.

- Selector-charge literal sinking reduces the unchanged, behavior-correct 4x4
  port from 143 to 141 cells. The general pass moves a literal through a
  compiler-owned selector store only after proving every incoming continuation;
  it removes an explicit stack lift and rotation. Its independently finalized
  candidate must beat the existing layout, and the final gate rechecks the
  literal, producer identity, CFG, stack, X1 and X2. Numeric-entry phase analysis
  distinguishes a fresh digit after a recall from an Enter-suppressed lift.
- The target remains 105 cells for a standard MK-61. The MK61S expanded model
  has 112 cells, a separate capacity rather than extra standard storage; 141
  fits neither profile. The current Nekromant size is 138 cells; its exact
  native baseline and the table above now agree.

- Atomic finalization now bounds rebindable companion targets during component
  placement instead of rejecting an unencodable chosen order afterward.
  Explicit lowering variants also replay the existing shrinking finalization
  fixed point after late layout. Together these remove a proved-dead store,
  reducing 4x4 from 130 to 129 cells without changing its high-level source or
  its manual input protocol. The same selector, data-use and CFG proofs apply
  to unrelated programs.
- A complete stable indirect loop family may become same-width empty-stack
  returns to physical 01. Its selector can then serve another helper without
  an inverse family swap. The neutral step is admitted only inside a fully
  proved, smaller downstream artifact; ordinary exchange candidates remain
  available. This reduces 4x4 from 132 to 130 cells without changing its source.
- Preserve the source UI and behavior: the player retry stop for an occupied
  cell must still expose `X=-99999999`, ordinary answers must expose the stack
  pair `X:Y`, documented `1..4` inputs and ordinary signed/fractional aliases
  must normalize like the original, extreme inputs must retain the MK-61's
  eight-digit rounding, wins must report the original fractional packed mask,
  and move selection must keep the source-style max/tie behavior.
- Only the manual input/STOP protocol and its visible `X:Y` results are the
  external contract. Occupied cells and logical line evolution are an internal
  model used to prove future UI behavior; their physical registers, initial and
  intermediate representations, selector values, and preload layout are not
  externally fixed. Any replacement must still prove the same later UI.
- Both the input path and internal diagonal indexes now use the generic signed
  `grid_norm` primitive. This deliberately follows the calculator's decimal
  execution instead of assuming mathematical modulo at the eight-digit
  rounding boundary. The main remaining size pressure is helper and ABI
  traffic around `grid_norm`, `cell_mask`, `packed_score`, `candidate_score`,
  and the line-update/check path.
- The generic natural-target component layout now moves only fallthrough-closed
  machine regions after an exact CFG/return-stack proof. It places a helper at
  the address already encoded by a stable internal preload and shortens three
  direct calls, reducing the proved full-search result from 166 to 163 cells.
- A generic semantic-alias pass now proves that a unary expression helper and
  an existing shared helper agree over the complete flow-sensitive finite input
  domain. Opaque call origins survive ordinary IR suffix sharing, while exact
  eight-digit input derivation, canonical `+0`, decimal helper execution,
  stack/return ABI, physical X1 continuation, numeric indirect targets, and the
  immutable helper body, final preload/layout artifact, and all relocated
  address operands are checked independently. Unknown input and post-proof body
  changes fail closed; unrelated synthetic programs cover both the positive and
  rejection paths.
- A one-parameter function whose complete body is a typed `grid_norm` or
  `grid_wrap` assignment can now consume its parameter directly from X and
  tail-forward to the shared primitive. Generic call threading and dead-proc
  elimination then remove the wrapper. Finally, candidate discovery compares
  proof-gated final layouts for the incumbent and every curated candidate
  instead of discarding an option because its temporary pre-layout addresses
  overflow. For this source that selects the general stack-resident option,
  places the shared normalizer at the existing stable R8 target, shortens five
  calls, and reduces the fully verified result from 163 to 154 cells.
- Later generic optimizer passes reduced the fully verified result from 154 to
  151 cells without source-specific recognition.
- A proved predecrement indexed-update ABI now carries each old bank element
  below the helper input on the stack. For linear selector sequences it folds
  the explicit decrement, indexed recall, and swap into `КхП0..3`; this reduces
  the intermediate result from 151 to 149 cells.
- Joint natural-target component layout treats several unrelated stable
  preload constants as simultaneous helper addresses, solves all component
  positions together, and proves the final CFG, return stack, X2, and runtime
  selectors in one artifact. Final candidate search retains both its joint and
  one-anchor Pareto forms so a locally shorter layout cannot regress the global
  result. At this stage the selected program remained 149 cells.
- Generic address-only selector reassignment compares the total benefit of all
  candidate call targets against the one-cell flows already using a stable
  preload. It may restore lower-value indirect flows to their equivalent direct
  commands, rebind the selector, and solve its new position jointly with fixed
  natural targets. The pass rejects written selectors, ordinary data recalls,
  indirect-memory projections, ambiguous targets, and any final artifact that
  fails exact CFG, return-stack, stack, X2, runtime-selector, or size proofs.
  Here it jointly shortens twelve calls while restoring one old flow, reducing
  the verified result from 149 to 144 cells.
- Exact signed decimal preloads whose complete integer mantissa survives the
  MK-61 eight-digit delivery step can now serve as natural-target selectors.
  The final machine decoder and runtime-selector proof remain authoritative;
  exotic, truncated, mutable, or generated values still fail closed. The
  additional candidates did not improve the selected 144-cell layout because
  their five-anchor assignments did not pass the bounded component geometry
  search.
- Compiler-generated constants may expose a proved two-digit fractional address
  suffix without fixing that suffix in the source-level arithmetic. The
  width-four `cell_mask` lowering now preloads the mathematical value `0.226`;
  complete-use provenance certifies that its final two mantissa digits are
  unobservable to the row-mask calculation. Natural-target layout rebuilds
  those digits from the selected helper address, then independently rechecks
  the final numeric decoder, CFG, return stack, data stack, X2 state, selector
  stability, and every ordinary data recall. An untagged user literal with the
  same numeric value blocks the proof. This selected `0.22600088`, shortened
  fourteen flows jointly, and reduced the verified result from 144 to 142
  cells.
- Exact final-layout fingerprints group option sets only when their complete
  machine items, preloads, register contracts, address-space model, and layout
  limits are byte-for-byte equivalent. This reduced 889 finalist option sets
  to 183 distinct proof inputs. The resulting generic final search selected a
  reverse-suffix-free packed-score accumulator layout and reduced the verified
  result from 142 to 141 cells.
- Callee-hole extraction now keeps invariant nested calls inside a shared
  skeleton and canonicalizes divergent source-only call annotations. This
  shares the complete four-line traversal without recognizing the game or its
  data representation and reduces the verified result from 141 to 138 cells;
  the generic natural-target layout then carries bounded helper entries through
  a proved fallthrough split and reduces the result to 137 cells. The remaining
  gap is 32 cells.
- The natural-target layout now admits sign-toggled stable selectors: a
  register written only by proved uninterruptible `П->X r; /-/; X->П r`
  triples stays a valid flow anchor when both signed spellings decode to the
  same target and are fixed points of the machine's selector write-back
  (eight-digit magnitudes such as `±99999999` -> `99`). The pinned write-back
  emulator fact also proves two-target sign selectors are unsound on stable
  registers, closing that line of investigation. The current artifact contains
  no toggle triple on a stable register, so this is enabling infrastructure
  (for example, for carrying a runtime-toggled mark sign inside an existing
  selector constant) rather than an immediate saving; the verified result
  stays at 137 cells.
- The charged-selector direct-flow reuse pass converts a direct `ПП addr` /
  `БП addr` into a one-cell `К`-form when a flow-sensitive value analysis over
  the execution-state graph proves a stable register holds exactly that
  address on every reaching path (from a preload or a runtime charge the
  program already performs for another indirect consumer), the value is a
  write-back fixed point, and the one-cell deletion cannot break any
  non-retargetable encoding. On this artifact it reuses the runtime-charged
  callee-hole selector `Re=51` for the direct `ПП 51` next to the charge-entry
  call, reducing the verified result from 137 to 136 cells. The remaining gap
  is 31 cells.
- The empty-stack loop-return machinery (a one-cell `К НОП` entry pad at
  physical 00 plus a post-layout pass converting proved empty-stack `БП 01`
  into one-cell `В/О`, exploiting the documented `В/О`-as-`БП 01` continuation
  pinned by `emulator_vo_empty_continuation_facts`) is size-neutral on this
  artifact: the pad costs one cell, the two converted loop returns save two,
  and the shifted geometry displaces one other proved rewrite, so padded and
  unpadded full-search winners tie at 136 cells. The pass and the
  `--empty-stack-loop-return` option remain available for shapes with three or
  more main-level loop returns, where the pad amortizes.
- A register-traffic audit of the 136-cell winner found 47 cells of register
  stores/recalls, of which exactly one is provably dead: the raw `y = entered()`
  store, overwritten by the normalized value right after a `grid_norm` call that
  touches no registers. The finalization dead-store pass already proves it (the
  exact-call-stack proof walks the resolved indirect call; regression-tested on
  a synthetic head shape), but the one-cell erasure fails closed in the selector
  rebind: it would shift the callee-hole charge entry off physical 99, which the
  layout deliberately pinned so the `-99999999` occupied-cell sentinel doubles
  as its charge constant, and the sentinel value is part of the visible UI
  contract. Every other register cell is live or protocol-pinned: the 22
  coordinate recalls cross helper calls that destroy X, the eight save/restore
  copies track the best move while both values stay live, and the remaining
  stores anchor the manual-entry protocol or feed indexed line updates. The
  remaining 31-cell gap will not come from register traffic; it requires
  structural changes.
- A dedicated first IR phase can use the bounded exact-return-stack proof
  (`exact_stack_dead_store_elimination`, candidate `exact-stack-dead-store`)
  before any address-sensitive lowering. It accepts only a wholly symbolic CFG:
  numeric operands, orphan address cells, and materialized indirect targets fail
  closed and remain the responsibility of the retargeted finalization
  transaction. The phase removes the raw entered() store and reproduces the
  original listing's input head: С/П resumes directly on the normalize call and
  raw `y` lives only in X. On this artifact the removal is a proved
  pessimization, which is why the option is candidate-searched rather than
  unconditional: the freed cell shifts the helper zone and the natural-target
  solver loses the `cell_mask` one-cell-call coincidence (three direct two-cell
  `ПП` replace three `К ПП d`), landing at 137; combining it with the
  empty-stack loop-return pad recovers the coincidences but loses the
  charged-selector reuse, tying at 136 again. The committed size baseline pins
  that 136-cell equilibrium.
- Generic final-layout helper recall hoisting moves one direct-register recall
  shared by every direct or proved single-target indirect call into the helper
  root. A relational CFG proof follows calls, branches, cycles, stack/X2 state,
  and return continuations. Numeric direct entries are retargeted by command
  identity; non-retargetable dual-use targets retain the minimum `К НОП`
  padding needed to preserve physical addresses. On this artifact the three
  `cell_mask` call sites become one root recall plus one anchored padding cell,
  reducing the verified result from 136 to 135 cells without source changes.
- Optimizer tests must use unrelated synthetic programs and local proof
  obligations. The tic-tac-toe fixture may lock only its size and observable
  UI; it must not select or justify an optimization by recognizing this game
  or its whole-program architecture.
- Generic packed-digit read-modify-write fusion now recognizes a single pure
  `digit_at(value, index)` transformed and written back through
  `digit_set(value, index, ...)`. When both indexes are proved to select the
  leading significant digit of a physical register-backed value, two
  register-synchronized X2 splices replace the repeated decimal-place
  arithmetic. This reduces `nekromant.mkpro` from 222 to 186 cells without
  changing its source; computed values, stack-only values, mismatched indexes,
  extra digit reads, and impure transforms retain the generic fallback.
- Generic `divmod-pair-fusion` shares each division between an integer-quotient
  sum and the immediately following matching remainder stores. Together with
  ordinary straight-line helper sharing, this reduces `nekromant.mkpro` from
  186 to 178 cells; aliases, reordered stores, mismatched divisors, and
  nonnumeric divisors retain the independent lowering.
- Generic interprocedural stack-through lowering keeps a one-parameter
  function argument below an independent pure producer and forwards both to
  the return expression. An exact finite CFG proof requires every caller
  continuation to erase the changed lower stack before it is observed. In
  combination with existing finalization passes this reduces `nekromant.mkpro`
  from 163 to 159 cells without changing the source.
- Generic guarded stack-SSA lowering keeps a two-parameter zero-guarded
  function call in `X:Y`. Its packed-digit composition consumes one binary
  operand directly from `Y` while the leading digit is produced in `X`, with a
  conservative fallback for every unproved expression or continuation. This
  reduces `nekromant.mkpro` from 159 to 155 cells without changing the source.
- Generic natural-target layout now retargets every independent compiler-owned
  address-only selector whose target moves with a selected component, including
  raw-BCD selector spellings. Each companion selector must already have one
  authoritative flow target, no ordinary data use, a stable unwritten register,
  and a literal runtime preload; final CFG, return-stack, data-stack, X2, command
  identity, and selector decoding are then proved again as one transaction. This
  lets the stack-SSA function layout compose with existing indirect branches and
  reduces `nekromant.mkpro` from 155 to 150 cells without changing its source.
- Generic guarded-countdown range analysis now proves a `counter 0..N` positive
  whenever it reaches its sole unit decrement: the field must have a positive
  literal initializer, its non-positive edge must terminate, and no other write
  or opaque raw effect may exist. This enables the existing `F L0`..`F L3`
  decrement-and-zero lowering without changing source semantics and reduces
  `nekromant.mkpro` from 150 to 145 cells. The same proof reduces the unrelated
  top-level `river-battle.mkpro` example from 95 to 90 cells.
- Destructive decrement/test lowering now runs before generic temporary-X
  forwarding, including inside nested control-flow blocks. Branch-consumer
  forwarding also refuses a purely X-resident register-backed value with any
  source-level read outside the proved producer/consumer run. Hardware
  `К П->X r` increments/decrements remain eligible because their side effect has
  already persisted the new register value. This prevents a nested update from
  being lost at its enclosing continuation and lets `lives--; if lives <= 0`
  use `F L2`, reducing `nekromant.mkpro` from 145 to 141 cells. Independent
  compiler and emulator probes exercise the same nested countdown shape without
  recognizing the game.
- Generic `branch-y-payload-forwarding` recognizes a two-way CFG diamond in
  which both arms consume the same single-use value through a commutative scalar
  update. Recalling the zero-tested guard after producing the value places the
  guard in `X` and the payload in `Y`; each arm then consumes `Y` directly, so
  the payload store and both recalls disappear. Def-use checks reject later
  reads, noncommutative consumers, and raw stack interaction. Composed with the
  existing stack function entries and final layout, this reduces
  `nekromant.mkpro` from 141 to 140 cells without changing its source.
- Generic interprocedural caller-X-to-Y forwarding carries a proved-live caller
  value through one-argument stack-entry calls. Ordinary dead-store elimination
  then removes the redundant register materializations, reducing
  `nekromant.mkpro` from 140 to 136 cells without changing its source.
- Generic floor-packed expression forwarding now composes with guarded
  stack-SSA function entries, and that composed finalist runs the same proved
  atomic absolute/dark layout rescue as an explicitly requested lowering. This removes
  the display scratch while retaining the smaller final geometry, reducing
  `nekromant.mkpro` from 136 to 133 cells without changing its source.
- Generic physical-00 return sharing handles every `БП 00` edge in one
  transaction. A reachable edge must carry an empty return stack; an edge
  absent from the complete authoritative CFG may participate as dead code only
  after the input CFG is rebuilt and matched exactly.
- Finalization now composes independent one-cell erasures across absolute
  relayouts. Numeric direct and proved indirect targets follow command identity
  in physical address space, while compiler-owned padding can be recycled as
  layout budget. A runtime-charged selector consumer carries its value-flow
  proof through that relayout and pins each non-retunable dynamic target to its
  original address. The final CFG, external entries, return stack, data stack,
  X2, indirect memory, selector values, and setup preloads are rebuilt after
  every accepted step. On this artifact the generic DSE, redundant-literal,
  empty-return tail-call fusion, padding recovery, and fallthrough-component
  transactions compose to reduce `tic-tac-toe-4x4.mkpro` from 133 to 125 cells
  without changing its source or recognizing the game.

For `tic-tac-toe-4x4`, the earlier 133-cell baseline included the corrected
one-based line update: line 1 changes units, so the coefficient of `pow10(line)`
is `+/-0.1`, not `+/-1`. The previous 129-cell port changed the adjacent decimal
digit and is not a valid behavior-preserving size comparison. The compiler
handles the required computed coefficient through the generic bounded-stack
pow10-delta lowering; the high-level source retains the original arithmetic
order and the explicit keyboard-input protocol.

На этапе восстановления исходного поведения 4x4 занимала 164 ячейки: обновления
линий используют коэффициент +/-0.1, ответ хранится отдельно от координат,
выигрыш не прерывает обход банков, а оценка позиции накапливается от 98
в исходном порядке. Занятость проверяется по дробной части битовой маски,
клетки перебираются сначала по X, затем по Y, как в оригинале. Ранее приведённые
меньшие размеры относятся к неполному порту и не являются эквивалентными
результатами оптимизации. Проверки на эмуляторе сравнивают изменение линий,
выигрыш, повтор занятой клетки, оценки всех 16 клеток и выбор хода
на трёх состояниях поля с оригинальным листингом.

Общее слияние `retained-operand-update-compare` сокращает корректный порт 4x4 с 184 до 164 ячеек. Оно использует сохранённый в Y операнд `К∧`, `К∨` или `К⊕` для сравнения состояния до и после обновления, сохраняя живые снимки и новые значения внутри ветвей. Ввод с маской из нескольких битов проверяется против оригинального листинга; проверка пересечения не подменяет сравнение старого и нового состояния. До лимита МК-61 остаётся 59 ячеек.

`joint-contextual-copy-layout` combines register-web allocation, per-caller
dead-or-fixed-point copy proofs and shared-prefix/jump placement. Its complete
transaction reduces the unchanged 4x4 port from 127 to 125 cells; deleting the
two copy cells alone would leave the same address-constrained padding. The
ordinary coordinate normalization, two-phase input and report logic are unchanged.

Canonical literal/store elision, complete selector-family allocation and
reopened shared-tail placement jointly reduce the unchanged 4x4 source from
123 to 122 cells. Literal deletion alone closes at 123, so the result belongs
to the combined transaction, not to an asserted local saving. This was the
unrestricted-input result. The later 117-cell human-first baseline used
the explicit decimal keyboard contract above. The 105-cell hardware target
is unchanged.
