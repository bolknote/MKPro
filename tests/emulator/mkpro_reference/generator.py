"""Generate bounded, well-typed programs without asking the compiler for coverage."""
from dataclasses import dataclass, field, replace
from decimal import Decimal
from random import Random
import re

from .runtime import Interpreter


@dataclass
class Case:
    index: int
    source: str
    inputs: list
    draws: list
    features: list
    variants: dict[str, str] = field(default_factory=dict)
    diagnostic: str | None = None

    # Explicit bounded prefix for streams. Finite cases must still halt.
    stop_limit: int | None = None

    def execute(self):
        return Interpreter(self.source, self.inputs, draws=self.draws,
                           steps=max(500, 60 * (self.stop_limit or 0)), max_stops=self.stop_limit).run()


def shape(source):
    # Constants alone do not buy a second slot. This includes range bounds,
    # comparisons, subscripts, exponents and formatting widths.
    return re.sub(r'(?<!\w)\d+(?:\.(?!\.)\d*)?(?:[Ee][+-]?\d+)?', '#', source)


# Sampling a new structure and preserving coverage of finite templates
# are separate obligations. Keep the historical random choices reproducible.
RANDOM_RELATIONS = ('mask-carry', 'mask-match', 'power-entry', 'square-input',
                    'argument-input', 'reused-input', 'partial-prompt',
                    'text-alias', 'renamed-formal', 'bank-roll', 'even-roll',
                    'half-roll', 'tiny-square', 'digit-position')
FLOW_RELATIONS = ('return-counter', 'swap-extrema', 'delayed-input', 'logical-input',
                  'nested-input', 'wrapped-input', 'mask-setup', 'mask-write',
                  'mask-slot', 'mask-parameters', 'mask-label', 'indexed-roll',
                  'absolute-roll', 'identity-parity', 'point-space', 'leading-point')
INTERACTIONS = ('tail-order', 'comparison-store', 'prompt-chain', 'prompt-argument',
                'mask-through-stop', 'mask-merge', 'mask-other-slot', 'mask-constant',
                'decimal-repeat', 'literal-zero', 'roll-copy', 'parity-bool',
                'sign-square', 'repeat-square', 'cell-input', 'shadow-range')
VALUE_RELATIONS = ('prompt-flag', 'prompt-short-circuit', 'power-subscript', 'power-formula',
                   'width-nested', 'width-point', 'width-cancel', 'width-slot', 'width-minus',
                   'mask-exit', 'mask-procedure', 'mask-actual', 'mask-subscript',
                   'sign-quotient', 'clamp-square', 'zero-update')
BOUNDARY_RELATIONS = ('repeat-field', 'signed-shift', 'correlated-sum', 'prompt-later',
                      'mask-loop', 'mask-dead', 'mask-unused', 'mask-all-slots',
                      'power-parameter', 'negated-product', 'equal-squares', 'square-base',
                      'hidden-part', 'tiny-dividend', 'equal-actuals', 'adjacent-minus',
                      'prompt-return', 'scaled-roll', 'helper-parity', 'clamped-roll')
STATE_RELATIONS = ('loop-store', 'join-store', 'countdown', 'mask-iteration', 'mask-indexed-write',
                   'power-ignored-input', 'power-known-value', 'fraction-limit', 'hidden-modulo',
                   'scale-chain', 'tiny-bound', 'draw-threshold')
DIALOGUE_RELATIONS = ('read-state', 'guard-fallback', 'display-snapshot', 'manual-value',
                      'manual-operand', 'mixed-store', 'mixed-choice', 'mixed-slots',
                      'neighbor-power', 'signed-cube', 'fraction-field', 'stored-divisor',
                      'variable-clamp', 'tiny-digit')
STORAGE_RELATIONS = ('input-gap', 'parameter-entry', 'clamp-key', 'width-scale', 'width-element',
                     'mask-self', 'mask-key', 'indirect-power', 'small-square', 'bounded-join',
                     'hidden-negation', 'digit-shift', 'computed-modulo', 'computed-clamp')
CONTEXT_RELATIONS = ('alias-equality', 'parameter-expression', 'guarded-effect', 'selector-offset',
                     'entered-negation', 'mask-variable-label', 'returned-alias', 'width-halves',
                     'width-bank-cancel', 'nested-tenths', 'quotient-bound', 'signed-factor',
                     'board-context', 'bounded-prompt', 'branch-restore')
EFFECT_RELATIONS = ('indirect-store', 'indirect-flag', 'index-reload', 'read-prelude',
                    'label-input', 'returned-product', 'signed-square', 'field-quotient',
                    'field-prefix', 'empty-after-erase', 'resumed-comparison')
STREAM_RELATIONS = ('stream-threshold', 'stream-clamp', 'stream-distance', 'stream-parity',
                    'stream-shift', 'stream-divisor', 'stream-call', 'stream-field-bound',
                    'stream-field-int', 'stream-offset', 'stream-projection', 'stream-shift-clamp',
                    'stream-field-distance', 'stream-remainder', 'stream-quotient')
# Recorded once from a reset MK-61 ROM running loop { pause(random(1..9)) }.
# These are outcomes, not the internal generator state or raw samples.
COLD_ROLLS = ('469189464167449179393976116174779463999177771971'
              '994146446946169177764146416944764793939761161747')
# bank-roll contributes a second independent variant.
REQUIRED_RELATIONS = (*RANDOM_RELATIONS, 'bank-absolute', *FLOW_RELATIONS, *INTERACTIONS,
                      *VALUE_RELATIONS, *BOUNDARY_RELATIONS, *STATE_RELATIONS,
                      *DIALOGUE_RELATIONS, *STREAM_RELATIONS, *STORAGE_RELATIONS,
                      *CONTEXT_RELATIONS, *EFFECT_RELATIONS)


class Builder:
    def __init__(self, seed, index):
        self.r = Random((seed << 32) + index)
        self.index = index
        self.pick = self.r.choice
        self.features = set()
        self.fields = {}
        self.functions = {}
        self.boards = []
        self.inputs = []
        self.draws = []
        self.body = []
        self.leaves = ['x', 'y', 'r']

    def digit(self):
        return self.r.randint(1, 5)

    def use(self, name):
        self.features.add(name)

    def atom(self):
        return self.pick(self.leaves + [str(self.digit())])

    def expr(self, nodes):
        # Split a node budget between siblings. The same grammar is used
        # inside updates, function calls, conditions and final observations.
        if nodes <= 0:
            return self.atom()
        op = self.pick(['+', '-', '*', 'sum', 'abs', 'sign', '!', '==', '<', '>',
                        'min', 'max', '%', 'int', 'frac', 'digit_at', 'grid_norm', 'sqr'])
        if op in ('sqr', 'grid_norm', 'digit_at') and nodes > 1:
            op = self.pick(['+', '-', 'abs', 'sign'])
        self.use(op)
        if op in ('abs', 'sign', 'sqr'):
            return f'{op}({self.expr(nodes-1)})'
        if op == '!':
            return f'!({self.expr(nodes-1)})'
        if op in ('int', 'frac'):
            return f'{op}(({self.expr(nodes-1)}) / {self.pick([2,4])})'
        if op == '%':
            return f'({self.expr(nodes-1)} % {self.pick([2,4])})'
        if op == 'grid_norm':
            return f'grid_norm({self.pick(["x","y"])}, {self.pick([2,4])})'
        if op == 'digit_at':
            return f'digit_at({self.pick(["x","y"])}, 1)'
        n = self.r.randrange(nodes)
        left = self.expr(n)
        right = self.expr(nodes - 1 - n)
        if op in ('min', 'max', 'sum'):
            return f'{op}({left}, {right})'
        return f'({left} {op} {right})'

    def predicate(self):
        test = self.expr(1)
        if self.r.randrange(2):
            op = self.pick(['&&', '||'])
            self.use(op)
            test = f'({test}) {op} ({self.atom()} {self.pick(["!=", "<", "=="])} {self.atom()})'
        return test

    def assign(self, depth=1):
        op = self.pick(['+=', '-=', '='])
        self.use(op)
        return f'r {op} {self.expr(depth)}'

    def step(self, kind):
        self.use(kind)
        if kind == 'branch':
            keyword = self.pick(['if', 'unless'])
            self.body.append(f'{keyword} {self.predicate()} {{ {self.assign()} }} else {{ {self.assign(0)} }}')
        elif kind == 'match':
            self.body.append(f'match {self.atom()} {{\n  1, 3 => {self.assign()}\n'
                             f'  otherwise => {self.assign(0)}\n}}')
        elif kind == 'loop':
            self.fields['i'] = 'counter 0..5'
            guard = self.pick(['break', 'continue'])
            self.use(guard)
            self.leaves.append('i')
            update = self.assign()
            self.leaves.pop()
            self.body.append(f'for i in 1..{self.digit() % 3 + 1} {{\n'
                             f'  if i == {self.pick(["x", "y"])} {{ {guard} }}\n  {update}\n}}')
        elif kind == 'while':
            self.fields['i'] = 'counter 0..5'
            self.body += [f'i = {self.digit()}', f'while i > 0 {{\n  {self.assign()}\n  i--\n}}']
        elif kind == 'prompt':
            self.body += [f'if {self.atom()} {{ pause({self.atom()}) }} else {{ pause({self.atom()}) }}',
                          f'r = {self.pick(["read()", "!read()", "read() + x", "read() - y"])}']
            self.inputs.append(self.digit())
        elif kind in ('bank', 'indexed-input'):
            self.fields['a'] = f'packed[1..2] = [{self.digit()}, {self.digit()}]'
            if kind == 'indexed-input':
                self.body.append(f'a[read()] {self.pick(["+=", "-=", "="])} {self.expr(1)}')
                self.inputs.append(self.pick([1, 2]))
                self.body += ['pause(a[1])', 'pause(a[2])', f'r += a[{self.pick([1, 2])}]']
                return
            self.fields['i'] = 'counter 1..2'
            self.body += ['i = read()']
            self.inputs.append(self.pick([1, 2]))
            self.leaves += ['a[i]', 'i']
            self.body += [f'a[i] {self.pick(["+=", "-=", "="])} {self.expr(1)}',
                          f'r {self.pick(["+=", "-=", "="])} a[i]']
        elif kind == 'function':
            arg = self.atom()
            op = self.pick(['+', '-', '*', '<'])
            self.functions['f'] = f'fn f(t) {{ return t {op} {self.pick(["x", "y", "t"])} }}'
            self.leaves.append(f'f({arg})')
            self.body.append(f'r {self.pick(["+=", "-=", "="])} f({self.expr(1)})')
        elif kind == 'effect':
            self.fields['n'] = 'packed = 0'
            self.functions['tick'] = 'fn tick(t) {\n  n++\n  return t + n\n}'
            test = f'{self.atom()} {self.pick(["<", "==", ">"])} {self.atom()}'
            self.body.append(f'if {test} {self.pick(["&&", "||"])} tick({self.atom()}) {{ {self.assign(0)} }}')
        elif kind == 'decimal':
            self.body.append(f'r = ({self.atom()} {self.pick(["+", "-"])} {self.pick(["0.5","0.25","0.125"])})')
        elif kind == 'power':
            self.fields['p'] = 'packed[1..2] = [2,3]'
            self.body.append(f'r = (-{self.pick(["x","y"])}) {self.pick(["^","**"])} p[{self.pick(["1+0","2"])}]')
        elif kind == 'raw':
            self.body.append('raw {\n  takes Y = ' + self.atom() + ', X = ' + self.atom() +
                             '\n  returns X -> r\n  clobbers X, Y, X1\n  code {\n    ' +
                             self.pick(['+', '-', '*']) + '\n  }\n}')
        elif kind == 'draw':
            n = self.digit()
            self.draws.append('0.4')
            # The output is independent of the random bits, the draw is observable.
            e = self.pick([f'random({n}..{n})', f'int(random({n}, {n+1}))'])
            self.body.append(f'r = {self.atom()} {self.pick(["+", "-"])} {e}')
        elif kind == 'board':
            self.boards.append('board field(1..4, 0..0)')
            self.fields.update(x='counter 1..4', y='counter 1..4', marks='cells(field) = 0')
            self.inputs[:2] = [self.r.randint(1, 4), self.r.randint(1, 4)]
            self.body.append(f'marks += {self.r.randint(1, 4)}')
            op = self.pick(['in', 'line_count', 'neighbor_count'])
            self.use(op)
            if op == 'in':
                self.body.append(f'if y in marks {{ {self.assign(0)} }}')
            else:
                self.body.append(f'r = {op}(marks, y)')
        elif kind == 'bits':
            bit = self.r.randrange(4)
            self.fields['m'] = f'packed = bit_or(bit_mask({bit}), bit_mask({bit+4}))'
            self.body.append(f'r = {self.atom()} {self.pick(["+", "-"])} bit_has(m, {self.pick(["x","y"])})')
        elif kind == 'pause':
            self.body.append(f'pause({self.expr(1)})')
        else:
            self.body.append(self.assign(2))

    def boundary_case(self):
        """Exercise values outside the positive digit grammar, within each field's domain."""
        kind = self.pick(['shared-input', 'fraction', 'match-word', 'cell', 'marks',
                          'conditional-input', 'screen-width', 'draw-path', 'raw-stack',
                          'remainder', 'hex-mask'])
        self.use(kind)
        small = [-9, -4, -1, '-0.25', 0, '0.125', '0.5', 1, 3, 5, 9]
        self.fields.update(x='packed', y='packed', r=f'packed = {self.digit()}')
        self.inputs = [self.pick(small), self.pick(small)]
        self.body = ['x = read()', 'y = read()']
        if kind == 'shared-input':
            a, b = self.pick([('x', 'y'), ('y', 'x')])
            self.body.append(f'r = {a} {self.pick(["+", "-", "*"])} {self.atom()}')
            self.body.append(f'r {self.pick(["+=", "-=", "*="])} ' +
                             self.pick([a, f'abs({a})', f'({a} < {b})', f'({a} + {b})']))
        elif kind == 'fraction':
            self.inputs[0] = self.pick([-4, 0, 4, '10.3125', '9.9999995', '0.99999999'])
            value = self.pick(['frac(-x)', 'frac(x)', 'x % 1', 'sqr(x)', 'x * y'])
            self.body.append(f'r = {self.pick(["max", "min"])}({value}, {self.pick(["y","-2","0"])})')
        elif kind == 'match-word':
            x = self.pick(['0.99999999', '9.9999995', '9.9999999', '-9.9999999', 10, 0])
            y = self.pick([x, 1, -10, 10, 0])
            self.inputs = [x, y]
            label = self.pick(['y', 'y + 0', 'abs(y)', '10', '1'])
            self.body.append(f'match x {{\n  {label} => r = {self.atom()}\n'
                             f'  otherwise => r = {self.expr(1)}\n}}')
        elif kind in ('cell', 'marks'):
            self.inputs = [self.r.randint(1, 4), self.r.randint(1, 4)]
            self.fields.update(x='counter 1..4', y='counter 1..4')
            if kind == 'marks':
                self.boards.append('board f(1..4, 0..0)')
                self.fields['m'] = 'cells(f) = 0'
                self.body += [f'm += {self.pick(["1", "x", "y"])}',
                              f'm {self.pick(["+=", "-="])} {self.pick(["x", "y"])}']
                op = self.pick(['line_count', 'neighbor_count', 'in'])
                self.use(op)
                q = self.pick(['x', 'y', '2'])
                result = f'!{q} in m' if op == 'in' else f'{op}(m, {q})'
                self.body.append(f'halt({result})')
                return
            self.fields['m'] = 'packed = 8.44'
            value = self.pick(['cell_mask(x,y)', 'cell_has(m,x,y)', 'diag_left_index(x,y)',
                               'diag_right_index(x,y)', 'cell_has(cell_set(m,x,y),y,x)'])
            self.use(value.split('(')[0])
            self.body.append(f'r = {self.atom()} {self.pick(["+", "-", "<", "=="])} {value}')
        elif kind == 'conditional-input':
            op = self.pick(['&&', '||'])
            self.use(op)
            self.body += [f'pause({self.atom()})', f'r = x {op} read()']
            if bool(Decimal(self.inputs[0])) == (op == '&&'):
                self.inputs.append(self.pick(small))
        elif kind == 'screen-width':
            self.fields.update(x='counter 0..99', y='counter 0..9')
            self.inputs = [self.pick([0, 4, 9, 10, 98, 99]), self.r.randint(0, 9)]
            field = self.pick(['x % 1000', 'min(x,98)', 'digit_add(x,2,7)', 'ABS(x)'])
            self.body.append(f'pause(1, {field})')
        elif kind == 'draw-path':
            n = self.digit()
            draw = self.pick([f'random({n}..{n})', f'int(random({n},{n+1},y))'])
            self.body.append(f'if x {{ r += {draw} }}')
            if Decimal(self.inputs[0]):
                self.draws.append('0.4')
            self.body += ['pause(r)', f'r -= random({n}..{n})']
            self.draws.append('0.4')
        elif kind == 'raw-stack':
            self.body[0] = 'x = READ() # first operand'
            ops = '\n    '.join(self.pick(['+', '-', '*']) for _ in range(3))
            self.body.append('raw {\n  takes T = x, Z = y, Y = r, X = 2\n'
                             '  returns X -> r\n  clobbers X, Y, Z, T, X1\n'
                             f'  code {{\n    {ops}\n  }}\n}}')
        elif kind == 'remainder':
            x, y = self.pick([(10, '9.9999995'), (12345678, '1.25'), (99999999, '0.5'),
                              (9468, '99.999999'), (-7, 3), (0, 2)])
            self.inputs = [x, y]
            self.body += [f'pause({x} % {y})', 'r = x % y']
        else:
            bit = self.r.randrange(0, 28, 4)
            self.body += [f'pause(bit_or(bit_mask({bit+3}),bit_mask({bit+2})))', self.assign(1)]
        self.body.append('pause(r)')
        self.body.append(f'halt(r {self.pick(["+", "-", "=="])} ({self.expr(1)}))')

    def roll_sequence(self):
        # The first three 1..9 rolls from reset are 4, 6, 9. These samples
        # specify those integer outcomes only, not the ROM's random digits.
        self.use('roll-sequence')
        self.draws = ['0.4', '0.6', '0.9']
        self.fields.update(a='packed', n='packed')
        self.functions['roll'] = 'fn roll() { return random(1..9) }'
        for stop in ('pause', 'pause', 'halt'):
            draw = self.pick(['roll()', 'random(1..9)'])
            if self.r.randrange(2):
                self.body.extend([f'a = {draw}', 'n = a'])
            else:
                self.body.append(f'n = {draw}')
            expr = self.pick(['abs(-n)', 'int(n)', 'n', 'n % 2', 'int(n / 2)'])
            self.body.append(f'{stop}({expr})')

    def interaction(self):
        """Combine a sensitive operation with a second, observable use."""
        kind = self.pick(['return-edge', 'unary-proof', 'exponent-entry', 'ordered-takes',
                          'joined-prompt', 'input-value', 'first-label', 'literal-screen',
                          'fraction-screen', 'mask-equality', 'loop-input', 'roll-sequence'])
        if kind == 'roll-sequence':
            self.roll_sequence()
            return
        self.use(kind)
        self.fields.update(x='packed', y='packed', r=f'packed = {self.digit()}')
        self.inputs = [self.pick([-2, 0, 1, 3, 5]), self.pick([-1, 0, 2, 4])]
        self.body = ['x = read()', 'y = read()']
        if kind == 'return-edge':
            self.fields['n'] = 'packed = 1'
            self.functions['tick'] = 'fn tick() {\n  n++\n  return n\n}'
            test = self.pick(['t', 't == 1', 't != 0', 't > 0'])
            self.functions['pick'] = ('fn pick(t) {\n  if ' + test +
                                      ' { return tick() }\n  return n\n}')
            self.body += [f'r = pick({self.atom()})', 'pause(r)', 'pause(n)']
        elif kind == 'unary-proof':
            self.inputs[1] = self.pick(['-0.5', '0.5', 1, 3])
            term = self.pick(['y - 3', '5 * y', 'y + 2', 'y - x', 'x * y'])
            limit = self.pick(['1', '2', 'x'])
            outer = self.pick(['int', 'sign', 'abs', 'frac'])
            self.body.append(f'r = {outer}(min({term}, {limit}))')
        elif kind == 'exponent-entry':
            self.inputs[1] = self.pick(['0.00000001', '-0.00000001', '0.99999999',
                                        '-0.99999999', '100000000'])
            self.body.append('r = ' + self.pick(['-y', 'int(-y)', 'frac(-y)', 'min(y, 2)']))
        elif kind == 'ordered-takes':
            self.fields['n'] = 'packed = 0'
            self.functions['tick'] = 'fn tick() {\n  n++\n  return n\n}'
            lhs = self.pick(['n', 'tick()', 'x', 'n + 1'])
            slots = self.pick(['X', 'Y'])
            other = 'Y' if slots == 'X' else 'X'
            self.body.append(f'raw {{\n  takes {slots} = {lhs}, {other} = tick()\n'
                             '  returns X -> r\n  clobbers X, Y, Z, T, X1\n  code { - }\n}')
            self.body.append('pause(n)')
        elif kind in ('joined-prompt', 'loop-input', 'input-value', 'first-label'):
            self.body.pop()
            if kind in ('joined-prompt', 'loop-input'):
                self.body.append(self.pick(['if x { pause(1) } else { pause(2) }',
                                            'match x {\n  0 => pause(1)\n  otherwise => pause(2)\n}']))
            else:
                self.body.append('pause(42)')
            if kind == 'joined-prompt':
                expr = self.pick(['read()', '!read()', 'read() == 0'])
                self.functions['ask'] = 'fn ask() { return ' + expr + ' }'
                self.body.append('y = ask()')
            elif kind == 'loop-input':
                self.body.append('for y in read()..3 { break }')
            elif kind == 'input-value':
                self.body.append('y = ' + self.pick(['x + !read()', 'x + (read() && 1)',
                                                      'max(x, !read())', 'x == (read() || 0)']))
            else:
                self.body.append('match x {\n  read() => y = 1\n  otherwise => y = 2\n}')
            self.body.append('r = y')
        elif kind == 'literal-screen':
            self.body.append(self.pick(['pause("1 2")', 'pause("3  4")', 'pause("1C2")',
                                        'pause("1.2")', 'pause("ЕГГОГ")']))
        elif kind == 'fraction-screen':
            self.fields['y'] = 'counter 0..99'
            self.inputs[1] = self.pick([0, 1, 10, 99])
            self.body.append('pause("L", y, ".", y)')
        elif kind == 'mask-equality':
            self.inputs[1] = self.pick([3, 2, 1])
            self.body.append('r = bit_set(8.8, y) == bit_set(8.8, y)')
        self.body.append('pause(r)')
        self.body.append(f'halt(r {self.pick(["+", "-", "=="])} ({self.expr(1)}))')

    def paired(self, relation=None):
        """Generate two source programs from the same semantic choices.

        Keep the relation local. The context after the changed operation
        observes both its result and any damage to live state or later draws.
        """
        if relation is None:
            relation = self.pick(RANDOM_RELATIONS)
        self.use('metamorphic')
        self.use(relation)
        self.fields.update(x='packed', y='packed', r=f'packed = {self.digit()}')
        self.inputs = [self.pick([-2, 0, 1, 3]), self.digit()]
        self.body = ['x = read()', 'y = read()']
        if relation in ('power-entry', 'tiny-square', 'digit-position') and self.r.randrange(5):
            # Also deliver the second answer at a calculated prompt.
            self.leaves = ['x', 'r']
            prompt = (self.pick(['abs(r)', 'r', 'sign(r)', 'sqr(r)', 'r + 1'])
                      if relation == 'digit-position' else self.expr(1).replace('y', 'x'))
            self.body.insert(1, f'pause({prompt})')
        if relation.endswith('-roll'):
            self.inputs, self.body = [], []
            self.fields = {'n': 'packed', 'a': 'packed[1..2]'}
            self.draws = ['0.4', '0.6', '0.9']
            left, right = [], []
            for stop in ['pause', 'pause', 'halt']:
                draw = self.pick(['random(1..9)', 'roll()'])
                if draw == 'roll()':
                    self.functions['roll'] = 'fn roll() { return random(1..9) }'
                slot = self.pick(['a[1]', 'a[2]']) if relation == 'bank-roll' else 'n'
                lhs, rhs = {'bank-roll': (f'int({slot})', slot),
                            'even-roll': ('!(n % 2)', 'n % 2 == 0'),
                            'half-roll': (self.pick(['int(0.5 * n)', 'int(n * 0.5)']),
                                          'int(n / 2)')}[relation]
                left.extend([f'{slot} = {draw}', f'{stop}({lhs})'])
                right.extend([f'{slot} = {draw}', f'{stop}({rhs})'])
            original, equivalent = '\n'.join(left), '\n'.join(right)
        elif relation.startswith('mask-'):
            # A carry into the next nibble fools a decimal subtraction.
            start = self.pick(['8.02', '8.12', '8.22', '8.32'])
            mask = f'bit_set({start}, 7)'
            label = self.pick(['bit_mask(0)', mask, '8.1', '8.2', '8.3', '8.4'])
            slot = self.pick(['direct', 'field', 'bank', 'function'])
            if slot == 'bank':
                self.fields['a'] = 'packed[1..2]'
                self.body.append(f'a[2] = {mask}')
                mask = 'a[2]'
            elif slot == 'field':
                self.fields['m'] = 'packed'
                self.body.append(f'm = {mask}')
                mask = 'm'
            elif slot == 'function':
                self.functions['bits'] = f'fn bits() {{ return {mask} }}'
                mask = 'bits()'
            op = self.pick(['==', '!=']) if relation == 'mask-carry' else '=='
            original = (f'r = {mask} {op} {label}' if relation == 'mask-carry' else
                        f'match {mask} {{\n {label} => r = 1\n otherwise => r = 0\n}}')
            equivalent = f'r = bit_xor({mask}, {label}) {op} 8'
        elif relation in ('power-entry', 'tiny-square'):
            self.inputs[1] = self.pick(['1E-8', '-1E-8', '1E8', '-1E8'] if relation == 'power-entry'
                                       else ['1E-50', '1E-51', '1E-70', '1E-99'])
            self.body.append('pause(-sqr(y))')
            original, equivalent = '-sqr(y)', '-(y * y)'
            if relation == 'tiny-square':
                self.body.append('halt((y ^ 2) * 1E99)')
            else:
                self.body.append('halt(sign(y) + x)')
        elif relation == 'square-input':
            self.body.append(f'pause({self.digit()})')
            self.inputs.append(self.digit())
            square = self.pick(['x ^ 2', 'sqr(x)', 'square(x)'])
            if square == 'square(x)':
                self.functions['square'] = 'fn square(p) { return p * p }'
            original = f'r = {square} + read()'
            equivalent = 'r = x * x + read()'
        elif relation == 'argument-input':
            self.body.append(f'pause({self.digit()})')
            self.inputs.append(self.digit())
            op = self.pick(['+', '-', '*'])
            arg = self.pick([self.atom(), 'sqr(x)', 'x + 1', '-2'])
            self.functions['ask'] = f'fn ask(p) {{ return read() {op} p }}'
            original, equivalent = f'r = ask({arg})', f'r = read() {op} ({arg})'
        elif relation == 'reused-input':
            self.inputs[0] = 0
            self.body = ['x = read()', 'if x { halt(9) }']
            original, equivalent = 'x = read()\nr = x', 'y = read()\nr = y'
            # Observe only the result, since the two traces intentionally
            # leave different values in the original input fields.
            if self.r.randrange(3) == 0:
                original, equivalent = 'x = read()\nhalt(r)', 'y = read()\nhalt(r)'
                self.body.append(original)
            else:
                self.body.extend([original, 'pause(r)', 'halt(' + self.pick([
                    'r', 'abs(r)', 'sqr(r)', 'r + 1', 'r == 0', 'r % 2']) + ')'])
        elif relation == 'partial-prompt':
            self.inputs[0] = self.digit()
            self.fields['k'] = f'packed = {self.inputs[0]}'
            self.inputs.append(self.digit())
            read = self.pick(['read()', 'int(read())'])
            prompt = f'{{ pause({self.digit()}) }}\nr = {read}'
            original, equivalent = 'if k ' + prompt, 'if x ' + prompt
        elif relation == 'text-alias':
            text = self.pick(['1E2', '3E4', 'O1', ' 1 ', 'О1', 'L O'])
            alias = text.replace('E', 'Е').replace('O', '0').replace('О', '0').strip()
            original, equivalent = f'pause("{text}")', f'pause("{alias}")'
        elif relation == 'renamed-formal':
            self.fields['a'] = 'packed[1..2]'
            original, equivalent = 'fn f(a) { return a }', 'fn f(t) { return t }'
            self.functions['f'] = original
        else:
            self.inputs = [self.pick([-99999999, -9999999, 99999999]), self.pick([1, 2])]
            digit = self.digit()
            original, equivalent = (f'halt(digit_set(x, y, {digit}))',
                                    f'halt(digit_set(x, {self.inputs[1]}, {digit}))')
        if relation not in ('reused-input', 'power-entry', 'tiny-square'):
            if relation != 'renamed-formal':
                self.body.append(original)
            if not (relation.endswith('-roll') or relation == 'digit-position'):
                self.body += ['pause(r)', f'halt(r {self.pick(["+", "-", "=="])} ({self.expr(1)}))']
        case = self.finish()
        assert case.source.count(original) == 1 and original != equivalent
        case.variants[relation] = case.source.replace(original, equivalent, 1)
        if relation == 'bank-roll':
            # All slots in this template hold positive integers. A second
            # identity exercises range propagation through a unary operator.
            case.variants['bank-absolute'] = case.source.replace('int(a[', 'abs(-a[')
        return case

    def flow_pair(self, relation):
        # The control must preserve the whole dialogue, not just its last value.
        self.use('metamorphic')
        self.use(relation)
        a, b = self.r.randint(1, 8), self.digit()
        self.fields = {'x': f'packed = {a}'}
        pause = f'pause({b})\n'
        if relation == 'return-counter':
            self.fields.update(i='packed', r='packed = 0')
            loop = f'for i in {a}..1 step -1 {{ r += i }}'
            fn = f'fn count() {{\n{loop}\nreturn {b}\n}}'
            original = fn + '\npause(count())'
            other = loop + f'\npause({b})'
            self.body.extend([original, 'pause(r)', 'halt(i)'])
        elif relation == 'swap-extrema':
            self.fields['y'] = 'packed'
            self.inputs = self.pick([['1E-99', '10'], ['1E-50', '1E50'], ['9E-99', '20'],
                                     ['-1E99', '-0.1'], ['9.9999995', '10'], ['9E99', '-9E99'],
                                     ['-9.9999995', '-10'], ['0', '1E-99']])
            op = self.pick(['min', 'max'])
            original, other = f'{op}(x, y)', f'{op}(y, x)'
            self.body = ['x = read()', 'y = read()', f'halt({original})']
        elif relation.endswith('-input'):
            self.inputs = [self.pick([0, 3, 5, -2])]
            if relation == 'delayed-input':
                self.fields['y'] = 'packed'
                original = f'y = {a}\nhalt(read())'
                other = f'y = {a}\nhalt(read() + y - {a})'
            elif relation == 'logical-input':
                original, other = 'halt(!x + read())', 'halt((x == 0) + read())'
            elif relation == 'nested-input':
                self.functions['inc'] = f'fn inc(t) {{ return t + {b} }}'
                self.functions['ask'] = 'fn ask(t) { return read() + inc(t) }'
                original, other = f'halt(ask({a}))', f'halt(read() + ({a} + {b}))'
            else:
                pause = f'if x {{ pause({b}) }}\n'
                self.functions['ask'] = 'fn ask() { return read() }'
                original, other = 'halt(ask())', 'halt(read())'
            self.body = [pause + original]
        elif relation.startswith('mask-'):
            mask = f'bit_set(8.{a - 1}2, 7)'
            label = f'8.{a}'
            compare = f'{mask} == {label}'
            other = f'halt(bit_xor({mask}, {label}) == 8)'
            if relation == 'mask-setup':
                original = f'packed = {compare}'
                self.fields['x'] = original
                other = f'packed = bit_xor({mask}, {label}) == 8'
                self.body = ['halt(x)']
            elif relation == 'mask-write':
                original = f'x = {mask}\nhalt(x == {label})'
            elif relation == 'mask-slot':
                self.fields['bank'] = 'packed[1..2]'
                original = f'bank[2] = {b}\nbank[1] = {mask}\nhalt(bank[1] == {label})'
            elif relation == 'mask-parameters':
                self.functions['eq'] = 'fn eq(p, q) { return p == q }'
                original = f'halt(eq({mask}, {label}))'
            else:
                original = f'match {mask} {{\n 8 + 0.{a} => halt(1)\n otherwise => halt(0)\n}}'
            if not self.body:
                self.body = [original]
        elif relation in ('indexed-roll', 'absolute-roll', 'identity-parity'):
            self.draws = ['0.4', '0.6', '0.9']
            self.fields['bank'] = 'packed[1..8]'
            def steps(target, expression):
                return '\n'.join(f'{target} = random(1..9)\n{stop}({expression})'
                                 for stop in ['pause', 'pause', 'halt'])
            if relation == 'indexed-roll':
                original, other = steps('bank[x]', 'int(bank[x])'), steps('bank[x]', 'bank[x]')
            elif relation == 'absolute-roll':
                original = '\n'.join(f'{stop}(abs(-random(1..9)))'
                                     for stop in ['pause', 'pause', 'halt'])
                other = original.replace('abs(-random(1..9))', 'random(1..9)')
            else:
                original, other = steps('x', '(x ^ 1) % 2'), steps('x', 'x % 2')
            self.body = [original]
        else:
            if relation == 'point-space':
                original, other = f'"{a} {b}.{a}"', f'{a}, " ", {b}, ".", {a}'
            elif relation == 'leading-point':
                original, other = f'".", {b}', f'0, ".", {b}'
            else:
                raise ValueError(f'unknown relation {relation}')
            self.body = [f'halt({original})']
        case = self.finish()
        assert case.source.count(original) == 1
        case.variants[relation] = case.source.replace(original, other, 1)
        return case

    def interaction_pair(self, relation):
        """Check the same value at two different transformation boundaries."""
        self.features.update(('metamorphic', 'interaction', relation))
        a, b = self.r.randint(1, 8), self.digit()
        self.fields = {'x': f'packed = {a}'}
        if relation == 'tail-order':
            self.fields.update(i='packed = 0', r='packed = 0')
            original, other = f'i + {b}', f'{b} + i'
            self.functions['go'] = (f'fn go() {{\n for i in 1..{a} {{ r += i }}\n'
                                    f' return {original}\n}}')
            self.body = ['pause(go())', 'pause(r)', 'halt(i)']
        elif relation == 'comparison-store':
            self.fields['y'] = 'packed'
            self.inputs = [self.r.randrange(2), b]
            op = self.pick(['<', '>', '=='])
            original, other = f'(y {op} {a}) == x', f'x == (y {op} {a})'
            self.body = ['x = read()', 'y = read()', f'halt({original})']
        elif relation in ('prompt-chain', 'prompt-argument'):
            self.inputs = [self.pick([-1, 0, 3])]
            self.functions.update(ask='fn ask() { return read() }',
                                  echo='fn echo() { return ask() }')
            self.body = [f'pause({b})']
            if relation == 'prompt-chain':
                self.body.append(f'x = {a}')
                original, other = 'echo()', 'read()'
            else:
                self.functions['plus'] = 'fn plus(t) { return echo() + t }'
                original, other = f'plus({a})', f'read() + {a}'
            original, other = f'halt({original})', f'halt({other})'
            self.body.append(original)
        elif relation.startswith('mask-'):
            mask, label = f'bit_set(8.{a - 1}2, 7)', f'8.{a}'
            slot = 'x'
            if relation == 'mask-through-stop':
                self.body = [f'x = {mask}', self.pick(['pause', 'preview']) + f'({b})']
            elif relation == 'mask-merge':
                self.inputs = [self.r.randrange(2)]
                self.body = [f'if read() {{ x = {mask} }} else {{ x = bit_mask(0) }}']
            elif relation == 'mask-other-slot':
                slot = 'bank[1]'
                self.fields['bank'] = f'packed[1..2] = [{mask}, {b}]'
            else:
                slot = mask
                label = self.pick([f'sum(8, 0.{a})', f'-(-8.{a})'])
            original, other = f'{slot} == {label}', f'bit_xor({slot}, {label}) == 8'
            self.body = [*self.body, f'halt({original})']
        elif relation == 'decimal-repeat':
            self.fields['y'] = f'packed = {b}'
            part = self.pick(['x', 'y', 'x + 0', 'y + 0'])
            original, other = f'x, ".", {part}', f'x + {part[0]} / 10'
            self.body = [f'halt({original})']
        elif relation == 'literal-zero':
            original, other = f'"L{a}.0"', f'"L{a}", ".", 0:01'
            self.body = [f'halt({original})']
        elif relation in ('roll-copy', 'parity-bool'):
            self.fields['n'] = 'packed'
            self.draws = ['0.4', '0.6', '0.9']
            def stream(expr):
                return '\n'.join(f'n = random(1..9)\nx = {a}\n{stop}({expr})'
                                 for stop in ('pause', 'pause', 'halt'))
            lhs, rhs = ('int(n)', 'n') if relation == 'roll-copy' else ('!!(n % 2)', 'n % 2')
            original, other = stream(lhs), stream(rhs)
            self.body = [original]
        elif relation in ('sign-square', 'repeat-square'):
            self.inputs = [self.pick(['1E-50', '2E-50', '-1E-51', '1E-60'])]
            sq = self.pick(['sqr(x)', '(x ^ 2)', '(x * x)'])
            if relation == 'sign-square':
                original, other = f'sign(-{sq})', f'-sign({sq})'
            else:
                original, other = f'{sq} == {sq}', 'x == x'
            self.body = ['x = read()', f'halt({original})']
        elif relation == 'cell-input':
            self.boards = ['board f(1..2, 1..2)']
            self.fields['m'] = 'cells(f) = 0'
            self.inputs = [self.pick([11, 12, 21, 22])]
            original, other = 'halt(x in m)', 'if x in m { halt(1) } else { halt(0) }'
            self.body = ['m += 11', 'x = read()', original]
        elif relation == 'shadow-range':
            original, other = f'fn random(t) {{ return {b} }}', f'fn spare(t) {{ return {b} }}'
            self.functions['random'] = original
            self.draws = ['0.4']
            self.body = [f'halt(random({a}..{a}))']
        else:
            raise ValueError(relation)
        case = self.finish()
        assert case.source.count(original) == 1
        case.variants[relation] = case.source.replace(original, other, 1)
        return case

    def value_pair(self, relation):
        """Move a value across a call, control-flow join or storage boundary."""
        self.features.update(('metamorphic', 'value-flow', relation))
        a, b = self.r.randint(1, 8), self.r.randint(0, 9)
        self.fields = {'x': f'packed = {a}'}
        if relation.startswith('prompt-'):
            self.inputs = [b]
            self.fields['x'] = f'packed = {b % 2}'
            self.body = [f'pause({a})']
            if relation == 'prompt-flag':
                self.functions['id'] = 'fn id(t) { return t }'
                original, other = 'id(!x)', '!x'
            else:
                original, other = '(x || 1)', '1'
            self.body.append(f'halt({original} + read())')
        elif relation.startswith('power-'):
            self.inputs = [-self.r.randint(1, 4)]
            if relation == 'power-subscript':
                slot = self.pick([1, 2])
                self.fields.update(k=f'counter 1..2 = {slot}', p='packed[1..2] = [3, 2]')
                original, other = self.pick(['p[k]', 'p[k + 0]']), str(4 - slot)
            else:
                n = self.r.randint(2, 4)
                self.fields['x'] = f'packed = {n}'
                original, other = self.pick([('(-x)', f'(-{n})'), ('(x + 1)', str(n + 1))])
            self.body = [f'halt(read() ^ {original})']
        elif relation.startswith('width-'):
            self.fields['y'] = f'counter 0..9 = {b}'
            if relation == 'width-nested':
                self.functions['inc'] = 'fn inc(t) { return t + 1 }'
                original, other = 'inc(inc(y))', '(y + 2):02'
            elif relation == 'width-point':
                self.fields['y'] = f'counter 0..99 = {b}'
                original, other = 'x, ".", y + 0', 'x + y / 100'
            elif relation == 'width-slot':
                self.fields['p'] = f'counter[1..2] 0..99 = [{b}, {a}]'
                original, other = 'p[1]', 'p[1]:02'
            elif relation == 'width-minus':
                original, other = 'y - -y', '(2 * y):02'
            else:
                original, other = 'y + y - y', 'y:01'
            self.body = [f'halt({original})' if relation == 'width-point' else f'halt(x, {original})']
        elif relation.startswith('mask-'):
            store = f'x = bit_set(8.{a - 1}2, 7)'
            # Include equal words and the decimal-carry trap 0A versus 10.
            operand = 'x'
            target = self.pick([f'8.{a}', f'bit_toggle(8.{a - 1}2, 7)'])
            if relation == 'mask-exit':
                self.inputs = [b]
                self.body = [f'if read() {{ {store} }} else {{ halt(3) }}']
            elif relation == 'mask-procedure':
                self.functions['fill'] = f'fn fill() {{ {store} }}'
                self.body = ['fill()']
            elif relation == 'mask-subscript':
                self.fields.update(k='counter 1..2 = 1', p='packed[1..2] = [0, 0]')
                self.body = [store.replace('x =', 'p[k] =')]
                operand = 'p[1 + 0]'
            else:
                self.functions['eq'] = 'fn eq(l, r) { return l == r }'
                self.body = [store]
            original = (f'eq({operand}, {target})' if relation == 'mask-actual'
                        else f'{operand} == {target}')
            other = f'bit_xor({operand}, {target}) == 8'
            self.body.append(f'halt({original})')
        elif relation in ('sign-quotient', 'clamp-square'):
            self.inputs = [f'{self.pick([-1, 1]) * a}E-50']
            if relation == 'sign-quotient':
                original, other = 'sign(-(x / 1E50))', '-sign(x / 1E50)'
            else:
                square = self.pick(['sqr(x)', 'x * x', 'x ^ 2'])
                original, other = f'min({square}, {a + 1})', square
                original, other = f'sign({original})', f'sign({other})'
            self.body = ['x = read()', f'halt({original})']
        elif relation == 'zero-update':
            original, other = self.pick(['x += 0', 'x -= 0']), ''
            if self.r.randrange(2):
                self.body = [f'pause({b})', f'x = !{a}', original, 'pause(x)', 'halt(x)']
            else:
                # The identity update may be the first consumer of a
                # definition whose code generation was postponed.
                self.fields['y'] = 'packed'
                self.inputs = [b]
                self.body = ['y = read()', 'x = y + 0.125', original, 'pause(x)', 'halt(x)']
        else:
            raise ValueError(relation)
        case = self.finish()
        assert case.source.count(original) == 1
        case.variants[relation] = case.source.replace(original, other, 1)
        return case

    def boundary_pair(self, relation):
        """Compare a boundary to an independent arithmetic or control-flow form."""
        self.features.update(('metamorphic', 'boundary', relation))
        a, b = self.r.randint(1, 8), self.r.randint(0, 9)
        self.fields = {'x': 'packed'}
        self.inputs = [b]
        self.body = ['x = read()']
        if relation in ('scaled-roll', 'helper-parity', 'clamped-roll'):
            # Three independent observations from a reset ROM. Vary the
            # spelling on each turn and require the complete dialogue.
            self.fields = {'n': 'packed'}
            self.inputs, self.draws, self.body = [], ['0.4', '0.6', '0.9'], []
            self.functions['roll'] = 'fn roll() { return random(1..9) }'
            if relation == 'helper-parity':
                self.functions['odd'] = 'fn odd(t) { return t % 2 }'
            if relation == 'clamped-roll':
                self.fields = {'p': 'packed[1..2]'}
            control = []
            for stop in ('pause', 'pause', 'halt'):
                draw = self.pick(['random(1..9)', 'roll()'])
                if relation == 'scaled-roll':
                    term = self.pick([f'0.5 * {draw}', f'{draw} * 0.5'])
                    original, other = f'int({term})', f'int({draw} / 2)'
                else:
                    if relation == 'helper-parity':
                        slot = 'n'
                        original, other = self.pick([('!!odd(n)', 'n % 2'),
                                                     ('!odd(n)', '1 - (n % 2)')])
                    else:
                        slot = self.pick(['p[1]', 'p[2]'])
                        original = self.pick([f'min({slot}, 9)', f'max({slot}, 1)'])
                        other = slot
                    self.body.append(f'{slot} = {draw}')
                    control.append(self.body[-1])
                self.body.append(f'{stop}({original})')
                control.append(f'{stop}({other})')
            case = self.finish()
            self.body = control
            case.variants[relation] = self.finish().source
            return case
        if relation == 'repeat-field':
            self.fields['x'] = 'counter 0..9'
            term = self.pick([f'x + {a}', f'x == {a}', f'x < {a}'])
            scale = 100 if '+' in term else 10
            original, other = f'{term}, {term}', f'({term}) * {scale + 1}'
        elif relation == 'signed-shift':
            self.fields['x'] = 'counter -9..9'
            self.inputs = [self.r.randint(-9, 9)]
            original, other = f'{a}, digit_add(x, 2, 1)', f'{a}, (x + 10):02'
        elif relation in ('correlated-sum', 'equal-actuals'):
            self.fields['x'] = 'counter 0..99'
            self.inputs = [self.r.randrange(100)]
            if relation == 'correlated-sum':
                term = self.pick(['2 * x - x', 'x * 2 - x', 'sum(x, x, -x)'])
                original, other = f'{a}, {term}', f'{a}, x:02'
            else:
                self.functions['sub'] = 'fn sub(u, v) { return u - v }'
                original, other = f'{a}, sub(x, x)', f'{a}, 0:01'
        elif relation == 'prompt-later':
            self.fields['x'] = f'packed = {a % 2}'
            self.body = [f'pause({a})']
            original = self.pick(['sum(!x, read())', 'digit_add(!x, 1, read())'])
            other = '!x + read()'
        elif relation.startswith('mask-'):
            word = f'bit_set(8.{a - 1}2, 7)'
            self.inputs, self.body = [], [f'x = {word}']
            operand = 'x'
            if relation == 'mask-loop':
                self.body.append(self.pick(['loop { break }', 'while 0 { break }']))
            elif relation == 'mask-dead':
                self.body.append(f'if 0 {{ x = {b} }}')
            elif relation == 'mask-unused':
                self.functions['fill'] = 'fn fill(t) { x = t }'
                self.functions['unused'] = 'fn unused(v) { fill(v) }'
                self.body = [f'fill({word})']
            else:
                self.fields = {'i': 'counter 1..2', 'p': 'packed[1..2] = [0, 0]'}
                self.inputs = [self.pick([1, 2])]
                self.body = ['i = read()', f'p[1] = {word}', f'p[2] = {word}']
                operand = 'p[i]'
            original, other = f'{operand} == 8.{a}', f'bit_xor({operand}, 8.{a}) == 8'
        elif relation == 'power-parameter':
            self.functions['power'] = 'fn power(t) { return 2 }'
            self.inputs = [-a]
            original, other = f'x ^ power({b})', 'sqr(x)'
        elif relation in ('negated-product', 'equal-squares', 'square-base', 'hidden-part'):
            self.inputs = [f'{self.pick([-1, 1]) * a}E-50']
            if relation == 'negated-product':
                term = self.pick(['0 - sqr(x)', 'sqr(x) * (-1)', '(-1) * sqr(x)'])
                original, other = f'sign({term})', '-sign(sqr(x))'
            elif relation == 'equal-squares':
                op = self.pick(['min', 'max'])
                original, other = f'sign({op}(sqr(x), sqr(x)))', 'sign(sqr(x))'
            elif relation == 'square-base':
                original, other = 'sign(min(sqr(x), x))', 'sign(x)'
            else:
                op = self.pick(['int', 'frac'])
                original = f'sign({op}(x / 1E{self.pick([50, 51, 52])}))'
                other = 'sign(x)' if op == 'frac' else '0'
        elif relation == 'tiny-dividend':
            self.inputs = [f'{self.pick([-1, 1]) * a}E-99']
            original, other = f'x % {self.pick([10, 100, 1000])}', 'x'
        elif relation == 'adjacent-minus':
            original, other = self.pick([('--x', 'x'), (f'{a}--x', f'{a} + x')])
        elif relation == 'prompt-return':
            self.functions['showval'] = 'fn showval(t) {\n  pause(t)\n  return t\n}'
            self.body = []
            original, other = f'showval({a}) + read()', 'x + read()'
        else:
            raise ValueError(relation)
        self.body.append(f'halt({original})')
        case = self.finish()
        replacement = f'halt({other})'
        if relation == 'prompt-return':
            replacement = f'pause({a})\nx = {a}\n{replacement}'
        case.variants[relation] = case.source.replace(f'halt({original})', replacement)
        return case

    def state_pair(self, relation):
        """Check values across back edges, calls, stores and machine operations."""
        self.features.update(('metamorphic', 'state', relation))
        a, b = self.r.randint(1, 8), self.r.randint(1, 5)
        self.fields = {'x': 'packed'}
        if relation in ('loop-store', 'join-store', 'countdown'):
            self.fields.update(j=f'packed = {a}', i='packed')
            self.body = ['x = 0']
            if relation == 'loop-store':
                op = self.pick(['+', '-'])
                self.body.append(f'for i in 1..{b} {{\nj{op}{op}\nx += j\n}}')
                original, other = f'j{op}{op}', f'j = j {op} 1'
            elif relation == 'join-store':
                self.inputs = [b]
                original, other = 'x = j', f'x = {a + b}'
                self.body.append(f'if read() {{\nj = {a + b}\nx = j\n}}')
            else:
                self.fields['v'] = 'packed[1..3] = [2,3,4]'
                original = f'for i in {b}..1 step -1 {{ j-- }}'
                other = 'i = 0\n' + '\n'.join(['j--'] * b)
                self.body += [original, 'pause(i)', 'pause(v[1])', 'pause(v[2])', 'pause(v[3])']
            self.body += ['pause(j)', 'halt(x)']
        elif relation in ('mask-iteration', 'mask-indexed-write'):
            word = f'bit_set(8.02, {a})'
            if relation == 'mask-iteration':
                self.fields['i'] = 'packed = 0'
                self.body = [f'x = {word}', f'while i < {b} {{\nx = {word}\ni++\n}}']
                operand = 'x'
            else:
                self.fields = {'i': 'counter 1..2', 'p': 'packed[1..2] = [0,0]'}
                self.inputs = [self.pick([1, 2])]
                self.body = ['i = read()', f'p[i] = {word}']
                operand = 'p[i]'
            original, other = f'{operand} == 8.{b}', f'bit_xor({operand}, 8.{b}) == 8'
            self.body.append(f'halt({original})')
        elif relation == 'power-ignored-input':
            self.functions['cube'] = 'fn cube(t) { return 3 }'
            self.fields['y'] = 'packed'
            self.inputs = [-a, b]
            original, other = 'halt(read() ^ cube(read()))', 'x = read()\ny = read()\nhalt(x * x * x)'
            self.body = [original]
        elif relation == 'power-known-value':
            self.fields['v'] = f'packed[1..2] = [{b}, 0]'
            self.inputs = [-a]
            original, other = f'x ^ ((v[1] == {b}) + 2)', 'x * x * x'
            self.body = ['x = read()', f'halt({original})']
        elif relation == 'fraction-limit':
            self.fields = {'x': 'counter 1..5', 'y': 'counter 1..5', 'i': 'counter 0..5',
                           'r': f'packed = {a}'}
            self.inputs = [self.digit(), b]
            original = ('for i in 1..2 {\nif i == x { continue }\nr -= (r < r)\n}\n'
                        'r += min(frac(y / 4), y)\npause(r)\nhalt(r + min(x, frac(3 / 4)))')
            other = 'r += frac(y / 4)\npause(r)\nhalt(r + 0.75)'
            self.body = ['x = read()', 'y = read()', 'r += y % 2', original]
        elif relation in ('hidden-modulo', 'scale-chain', 'tiny-bound'):
            n = self.pick([-a, a])
            self.inputs = [f'{n}E-50']
            if relation == 'hidden-modulo':
                original, other = f'sign((x / 1E{50 + b}) % 1)', 'sign(x)'
            elif relation == 'scale-chain':
                self.inputs = [f'{n}E-99']
                original, other = 'int(x * 0.1 * 0.1) == 0', 'int(x / 100) == 0'
            else:
                bound = self.pick(['0.01', '0.1', '2'])
                original, other = f'sign(min(sqr(x), {bound}))', 'sign(sqr(x))'
            self.body = ['x = read()', f'halt({original})']
        elif relation == 'draw-threshold':
            # Range 1..9 makes each quotient either zero or one.
            self.draws = ['0.4', '0.6', '0.9']
            left, right = [], []
            for stop in ('pause', 'pause', 'halt'):
                k = self.r.randint(4, 8)
                left.append(f'{stop}(random(1..9) > {k})')
                right.append(f'{stop}(int(random(1..9) / {k + 1}))')
            original, other = '\n'.join(left), '\n'.join(right)
            self.body = [original]
        else:
            raise ValueError(relation)
        case = self.finish()
        case.variants[relation] = case.source.replace(original, other)
        return case

    def dialogue_pair(self, relation):
        """Check input effects and representation at their next observable use."""
        self.use(relation)
        d, key = self.r.randint(1, 9), self.r.randint(1, 9)
        self.inputs = [key]
        prompt = f'pause({d})'
        if relation == 'read-state':
            self.fields['x'] = f'packed = {d}'
            self.functions['get'] = 'fn get() {\nx = read()\nreturn x\n}'
            original, other = 'pause(get())', 'x = read()\npause(x)'
            self.body = [original, 'halt(x)']
        elif relation == 'guard-fallback':
            op = self.pick(['&&', '||'])
            self.fields['x'] = 'packed'
            x = self.pick([0, key])
            taken = bool(x) == (op == '&&')
            self.inputs = [x, *([self.digit()] if taken else []), key]
            original, other = f'x {op} read()', f'(x != 0) {op} read()'
            self.body = ['x = read()', prompt, f'halt(({original}) + read())']
        elif relation == 'display-snapshot':
            self.fields.update(i=f'counter 0..9 = {self.digit()}', x='packed')
            self.functions['inc'] = 'fn inc() {\ni++\nreturn i\n}'
            original = 'pause(i, read(), inc())'
            other = 'x = read()\npause(i, x, inc())'
            self.body = [prompt, original, 'halt(i)']
        elif relation in ('manual-value', 'manual-operand'):
            self.use('entered')
            if relation == 'manual-value':
                self.fields['x'] = 'counter 0..9'
                original = 'entered(0, 9)'
                self.body = [prompt, f'x = {original}']
                value = 'x'
            else:
                self.fields['x'] = f'packed = {self.digit()}'
                original = 'entered()'
                self.body = [prompt]
                value = self.pick(['x - entered()', 'entered() - x', 'x + entered()',
                                   'x * entered()', 'sum(x, entered())'])
            other = 'read()'
            for _ in range(self.r.randrange(3)):
                value = self.pick([f'({value}) + {d}', f'({value}) - {d}', f'({value}) * {d}',
                                   f'abs({value})', f'sign({value})', f'({value}) == {d}'])
            self.body.append(f'halt({value})')
        elif relation in ('mixed-store', 'mixed-choice', 'mixed-slots'):
            self.fields['i'] = 'counter 1..2'
            self.inputs = [self.r.randint(1, 2)]
            self.body = ['i = read()']
            if relation == 'mixed-slots':
                self.fields['a'] = 'packed[1..2] = [0, 0]'
                self.body += ['a[i] = bit_set(8.02, 7)', f'a[3 - i] = {d}.1']
                original, other = 'halt(a[i] == 8.1)', 'halt(0)'
            else:
                self.functions['choose'] = (f'fn choose(t) {{\nif t == 1 {{ return {d}.1 }}\n'
                                             'return bit_set(8.02, 7)\n}')
                label = self.pick(['8.1', 'bit_set(8.02, 7)'])
                equal = 'i == 2' if label != '8.1' else ('i == 1' if d == 8 else '0')
                other = f'halt({equal})'
                if relation == 'mixed-store':
                    self.fields['x'] = 'packed'
                    self.body.append('x = choose(i)')
                    op = self.pick(['==', '!='])
                    original = f'halt(x {op} {label})'
                    if op == '!=':
                        other = f'halt(!({equal}))'
                else:
                    original = f'match choose(i) {{\n{label} => halt(1)\notherwise => halt(0)\n}}'
            self.body.append(original)
        elif relation == 'neighbor-power':
            self.fields['v'] = f'packed[1..2] = [3, {d}]'
            self.inputs = [-key]
            original, other = '((v[1] == 3) + 2)', '3'
            self.body = [f'v[2] = {self.digit()}', f'halt(read() ^ {original})']
        else:
            self.use('extended-order')
            self.fields['x'] = 'packed'
            self.inputs = [f'{key}E-{self.r.randint(50, 54)}']
            self.body = ['x = read()']
            if relation == 'signed-cube':
                original, other = 'sign(-(x ^ 3))', '-sign(x)'
            elif relation == 'fraction-field':
                self.fields['y'] = f'packed = {d}E-51'
                original, other = 'int(x * y)', f'int(x * {d}E-51)'
            elif relation == 'stored-divisor':
                self.fields['y'] = f'packed = {d}'
                original, other = 'sign(sqr(x) % y)', 'sign(sqr(x))'
            elif relation == 'variable-clamp':
                self.fields['y'] = 'packed'
                self.inputs.append(d)
                self.body.append('y = read()')
                original, other = 'sign(min(sqr(x), y))', 'sign(min(y, sqr(x)))'
            elif relation == 'tiny-digit':
                original, other = f'digit_at(x * {d}E-51, 1)', '0'
            else:
                raise ValueError(relation)
            self.body.append(f'halt({original})')
        case = self.finish()
        case.variants[relation] = case.source.replace(original, other)
        return case

    def storage_pair(self, relation):
        """Compare equivalent programs at storage, keyboard and arithmetic boundaries."""
        self.use(relation)
        d, key = self.r.randint(1, 9), self.r.randint(1, 9)
        self.inputs = [key]
        self.fields['x'] = 'packed'
        if relation in ('input-gap', 'parameter-entry'):
            if relation == 'input-gap':
                self.functions['ask'] = 'fn ask() {\nx = read()\nreturn x\n}'
                self.body = [f'pause({d})', f'x = {key}']
                original, other = 'halt(ask())', 'halt(read())'
            else:
                self.functions['ask'] = 'fn ask(t) {\nx = read()\nreturn x + t\n}'
                self.body = [f'pause({key})']
                original, other = f'halt(ask({d}))', f'halt(read() + {d})'
        elif relation == 'clamp-key':
            self.inputs = [f'{key}E-{self.r.randint(10, 99)}']
            self.body = ['x = read()']
            original, other = 'halt(-max(x, 0))', 'halt(-x)'
        elif relation == 'width-scale':
            self.fields['x'] = 'counter 0..99'
            self.inputs = [self.r.randrange(100)]
            self.body = ['x = read()']
            decimal, k = self.pick([('0.5', 2), ('0.25', 4), ('0.1', 10)])
            original = f'halt({d}, x * {decimal} * {k})'
            other = f'halt({d}, x)'
        elif relation == 'width-element':
            self.fields = {'a': f'counter[1..2] 0..99 = [{d}, {key}]'}
            self.inputs = []
            term = self.pick(['a[1]', 'a[2]'])
            original = f'halt(1, 2 * {term} - {term})'
            other = f'halt(1, {term})'
        elif relation == 'mask-self':
            self.inputs = [self.r.randint(1, 2)]
            self.functions['choose'] = (f'fn choose(t) {{\nif t == 1 {{ return {d}.1 }}\n'
                                        'return bit_set(8.02, 7)\n}')
            self.body = ['x = choose(read())']
            op = self.pick(['==', '!='])
            original, other = f'halt(x {op} x)', f'halt({int(op == "==")})'
        elif relation == 'mask-key':
            self.inputs = [f'8.{d}']
            self.body = ['x = read()']
            op = self.pick(['==', '!='])
            original = f'halt(bit_set(8.02, 7) {op} x)'
            other = f'halt(bit_set(8.02, 7) {op} bit_or(x, 8))'
        elif relation == 'indirect-power':
            self.fields = {'a': f'packed[1..2] = [3, {d}]', 'b': 'packed[1..2] = [2, 1]'}
            self.inputs = [-key]
            original = f'a[b[1]] = {d}\nhalt(read() ^ a[1])'
            other = f'a[2] = {d}\nhalt(read() ^ 3)'
        elif relation == 'small-square':
            self.boards = ['board f(0..1, 0..1)']
            self.fields = dict(a='coord(f)', b='coord(f)', q='coord(f)', m='cells(f) = 0')
            self.inputs = [self.pick([0, 1, 10, 11]) for _ in range(3)]
            self.body = ['a = read()', 'b = read()', 'q = read()']
            if self.r.randrange(2):
                count = 'line_count'
                formula = '1 + (a != b && (q == a || q == b))'
            else:
                count = 'neighbor_count'
                formula = '(a != q) + (b != q && a != b)'
            original = f'm += a\nm += b\nhalt({count}(m, q))'
            other = f'halt({formula})'
        elif relation == 'bounded-join':
            self.fields = dict(x='counter 1..5', y='counter 1..5', r=f'packed = {d}')
            self.inputs = [self.digit(), self.digit()]
            self.body = ['x = read()', 'y = read()']
            head = (f'r = max({self.r.randint(5, 9)}, r)\nmatch y {{\n1, 3 => r += y + {d}\n'
                    'otherwise => r += x\n}\nr += frac(x / 2) * x')
            original = head + '\nhalt(min(min(r, x), y + y))'
            other = 'halt(min(x, y + y))'
        else:
            self.inputs = [f'{key}E-{self.r.randint(50, 54)}']
            self.body = ['x = read()']
            if relation == 'hidden-negation':
                op = self.pick(['abs', 'frac'])
                original, other = f'halt(sign(-{op}(sqr(x))))', 'halt(-sign(sqr(x)))'
            elif relation == 'digit-shift':
                self.inputs = [f'{key}E-99']
                original = 'halt(sign(digit_set(x / 10 / 10, 1, 0)))'
                other = 'halt(sign(x))'
            elif relation in ('computed-modulo', 'computed-clamp'):
                self.fields['z'] = 'packed'
                self.inputs.append(d)
                self.body.append('z = read()')
                rhs = f'z + {key}'
                expr = (f'sqr(x) % ({rhs})' if relation == 'computed-modulo'
                        else f'min(sqr(x), {rhs})')
                original, other = f'halt(sign({expr}))', 'halt(sign(sqr(x)))'
            else:
                raise ValueError(relation)
        self.body.append(original)
        case = self.finish()
        case.variants[relation] = case.source.replace(original, other)
        return case

    def context_pair(self, relation):
        """Keep the observable trace when changing where an operand is evaluated."""
        self.use(relation)
        d, key = self.r.randint(1, 9), self.r.randint(1, 9)
        self.fields['x'] = 'packed'
        self.inputs = [key]
        self.body = ['x = read()']
        if relation == 'alias-equality':
            self.fields.update(a='packed', b='packed')
            self.body.extend(['a = x', 'b = x'])
            original, other = 'halt(a == b)', 'halt(1)'
        elif relation == 'parameter-expression':
            self.functions['ask'] = 'fn ask(t) {\nx = read() + 1\nreturn x + t\n}'
            self.body = [f'pause({key})']
            original, other = f'halt(ask({d}))', f'halt(read() + 1 + {d})'
        elif relation == 'guarded-effect':
            self.inputs = [self.r.randrange(2), key]
            self.fields['y'] = f'packed = {d}'
            self.functions['inc'] = 'fn inc() {\ny++\nreturn y\n}'
            self.body.append(f'pause({d})')
            original = 'halt((x && inc()) + read())'
            other = 'halt((x != 0 && inc()) + read())'
        elif relation == 'selector-offset':
            self.fields['x'] = f'packed = {key}'
            self.body = [f'pause({d})']
            original = f'match x + 0 {{\nread(), {d} => halt(1)\notherwise => halt(0)\n}}'
            other = original.replace('x + 0', 'x')
        elif relation == 'entered-negation':
            self.inputs = [f'{key}E{self.pick([-1, 1]) * d}']
            self.body = [f'pause({key})']
            original, other = 'halt(-entered())', 'halt(-read())'
        elif relation == 'mask-variable-label':
            self.fields['y'] = 'packed'
            self.inputs = [self.pick(['8.1', '8.2'])]
            self.body = ['x = bit_set(8.02, 7)', 'y = read()']
            original = f'match y {{\nx => halt({d})\notherwise => halt(0)\n}}'
            other = f'if y == x {{ halt({d}) }}\nhalt(0)'
        elif relation == 'returned-alias':
            self.functions['id'] = 'fn id(z) { return z }'
            self.functions['choose'] = (f'fn choose(t) {{\nif t == 1 {{ return {d}.1 }}\n'
                                        'return bit_set(8.02, 7)\n}')
            self.inputs = [self.pick([1, 2])]
            self.body = ['x = choose(read())']
            original, other = 'halt(x == id(x))', 'halt(x == x)'
        elif relation == 'width-halves':
            self.fields['x'] = 'counter 0..99'
            self.inputs = [self.r.randint(0, 99)]
            part = self.pick(['x / 2 + x / 2', 'x * 2 * 0.5', 'x + 0.5 - 0.5'])
            original, other = f'halt({d}, {part})', f'halt({d}, x)'
        elif relation == 'width-bank-cancel':
            self.fields = {'v': f'counter[1..2] 0..99 = [{self.r.randint(0, 99)}, {key}]'}
            self.inputs, self.body = [], []
            original, other = f'halt({d}, sum(v[1], v[1], -v[1]))', f'halt({d}, v[1])'
        elif relation in ('nested-tenths', 'quotient-bound', 'signed-factor'):
            self.inputs = [f'{key}E-99']
            if relation == 'nested-tenths':
                self.functions['tenth'] = 'fn tenth(t) { return t / 10 }'
                original, other = 'halt(sign(tenth(tenth(x))))', 'halt(sign(x))'
            elif relation == 'quotient-bound':
                original, other = f'halt(sign(min(x / 10, {d})))', 'halt(sign(x))'
            else:
                self.inputs = [f'{key}E-50']
                self.fields['y'] = 'packed = 1E-51'
                original, other = 'halt(sign(frac(x * -y)))', 'halt(-sign(x))'
        elif relation == 'board-context':
            self.boards = ['board f(0..1, 0..1)']
            self.fields = dict(a='coord(f)', b='coord(f)', q='coord(f)', m='cells(f) = 0')
            self.inputs = [self.pick([0, 1, 10, 11]) for _ in range(3)]
            self.body = ['a = read()', 'b = read()', 'q = read()', 'm += a', 'm += b']
            original = f'halt({d} + line_count(m, q))'
            other = f'halt({d + 1} + (a != b && (q == a || q == b)))'
        elif relation == 'bounded-prompt':
            self.fields.update(x='counter 1..5', y='counter 1..5', r='packed = 1')
            self.inputs = [self.digit(), self.digit()]
            self.body.append('y = read()')
            original = ('match 1 {\n1, 3 => r += min(x, r)\notherwise => r -= y\n}\n'
                        'r += 0.25\npause(r)\nhalt(max(abs(x), r))')
            other = 'pause(2.25)\nhalt(max(x, 2.25))'
        elif relation == 'branch-restore':
            self.fields['y'] = 'packed'
            self.inputs = [key, key]
            self.body.append('y = read()')
            original = 'if x == y { x -= y } else { x += y }\nhalt(x)'
            other = 'if x == y { halt(0) }\nhalt(x + y)'
        else:
            raise ValueError(relation)
        self.body.append(original)
        case = self.finish()
        case.variants[relation] = case.source.replace(original, other)
        return case

    def effect_pair(self, relation):
        """Compare evaluation order, address lifetimes and decimal boundaries."""
        self.use(relation)
        d, key = self.r.randint(1, 9), self.r.randint(1, 9)
        self.fields['x'] = 'packed'
        self.inputs = [key]
        self.body = ['x = read()']
        if relation in ('indirect-store', 'indirect-flag', 'index-reload'):
            self.fields = dict(i='counter 0..1', a=f'packed[0..1] = [{d}, {key}]', t='packed')
            self.inputs = [self.r.randrange(2)]
            self.body = ['i = read()']
            if relation == 'index-reload':
                self.functions['flip'] = 'fn flip() {\ni = 1 - i\nreturn i\n}'
                original, other = 'halt(a[i] + flip() + a[i])', f'halt({d + key} + 1 - i)'
            else:
                op = self.pick(['=', '+=']) if relation == 'indirect-store' else '='
                rhs = 'a[1 - i]' if relation == 'indirect-store' else f'i == {1 - self.inputs[0]}'
                original, other = f'a[i] {op} {rhs}', f't = {rhs}\na[i] {op} t'
                self.body.extend([original, 'halt(a[0] * 100 + a[1])'])
                case = self.finish()
                case.variants[relation] = case.source.replace(original, other)
                return case
        elif relation == 'read-prelude':
            self.functions['ask'] = f'fn ask(t) {{\nx = {d} + read()\nreturn x + t\n}}'
            self.body = [f'pause({key})']
            original, other = f'halt(ask({d}))', f'halt({d} + read() + {d})'
        elif relation == 'label-input':
            self.fields['x'] = f'packed = {key}'
            self.body = [f'pause({d})']
            original = 'match x + 0 {\nread() + 1 => halt(3)\notherwise => halt(4)\n}'
            other = 'if x == read() + 1 { halt(3) }\nhalt(4)'
        elif relation == 'returned-product':
            self.fields['y'] = 'packed'
            self.functions['mul'] = 'fn mul(t) { return t * y }'
            self.body.append('y = read()')
            self.inputs = [f'{d}E-50', f'{key}E-50']
            expr = self.pick(['sign(-mul(x))', 'sign(mul(x) / mul(x))'])
            original, other = f'halt({expr})', 'halt(-1)' if '-' in expr else 'halt(1)'
        elif relation == 'signed-square':
            self.inputs = [f'{d}E-50']
            original, other = f'halt(sign(max(-sqr(x), -{key})))', 'halt(-1)'
        elif relation == 'field-quotient':
            self.fields['k'] = 'packed = 0.5'
            self.inputs = [f'0.9999999{d}']
            original, other = 'halt(x / 0.5)', 'halt(x / k)'
        elif relation == 'field-prefix':
            self.fields['x'] = 'counter 0..256'
            self.inputs = [self.r.randrange(1, 257)]
            expr = self.pick(['sum(x / 2, x / 2)', 'x / 2 + x / 2'])
            original, other = f'halt({d}, {expr})', f'halt({d}, x:03)'
        elif relation == 'empty-after-erase':
            self.boards = ['board f(0..1, 0..1)']
            self.fields = dict(a='coord(f)', q='coord(f)', m='cells(f) = 0')
            self.inputs = [self.pick([0, 1, 10, 11]) for _ in range(2)]
            self.body = ['a = read()', 'q = read()']
            test = self.pick(['q in m', 'neighbor_count(m, q)', 'line_count(m, q)'])
            original, other = f'm += a\nm -= a\nhalt({test})', 'halt(0)'
        elif relation == 'resumed-comparison':
            self.fields['r'] = f'packed = {d}'
            self.body.extend([f'if r > r {{ r += {key} }}', 'pause(x)', 'pause(0)'])
            original, other = f'halt({d} < r)', 'halt(0)'
        else:
            raise ValueError(relation)
        self.body.append(original)
        case = self.finish()
        case.variants[relation] = case.source.replace(original, other)
        return case

    def stream_pair(self, relation, *, full=False):
        self.use(relation)
        self.use('rom-series')
        self.fields['n'] = 'packed'
        limit = len(COLD_ROLLS) if full else self.r.randint(9, 24)
        # One representative per bucket, only for this exact 1..9 range.
        self.draws = ['0.' + digit for digit in COLD_ROLLS[:limit]]
        k = self.r.randint(2, 8)
        draw = 'n = random(1..9)'
        if relation in ('stream-field-bound', 'stream-field-int'):
            self.fields['k'] = f'packed = {k}'
            op = self.pick(['min', 'max'])
            original = 'int(n / k)' if relation == 'stream-field-int' else f'{op}(n, k)'
            other = original.replace('k', str(k))
        elif relation == 'stream-offset':
            shift = self.r.randint(-1, 9)
            original = f'(n {shift:+d}) % 2'
            other = '1 - n % 2' if shift % 2 else 'n % 2'
        elif relation == 'stream-shift':
            original, other = f'n - {k} > 0', f'n > {k}'
        elif relation == 'stream-divisor':
            self.fields['k'] = f'packed = {k}'
            original, other = 'n % k', f'n % {k}'
        elif relation == 'stream-call':
            self.functions['roll'] = 'fn roll() { return random(1..9) }'
            draw = 'a[i] = roll()'
            self.fields.update(a='packed[1..2]', i=f'counter 1..2 = {self.pick([1, 2])}')
            original, other = '!!(a[i] % 2)', 'a[i] % 2'
            if self.r.randrange(2):
                draw = ''
                original, other = '!!(roll() % 2)', 'roll() % 2'
        elif relation == 'stream-threshold':
            self.fields['k'] = f'packed = {k}'
            op = self.pick(['>', '==', '<', '!='])
            original, other = f'n {op} k', f'n {op} {k}'
        elif relation == 'stream-clamp':
            name = self.pick(['min', 'max'])
            original, other = f'{name}(n, {k})', f'{name}({k}, n)'
        elif relation == 'stream-projection':
            self.fields['k'] = 'packed = 2'
            self.functions['div'] = 'fn div(t,u) { return int(t / u) }'
            original, other = 'div(n, k)', 'int(n / 2)'
        elif relation == 'stream-shift-clamp':
            op = self.pick(['min', 'max'])
            original, other = f'{op}(n + 1, {k+1})', f'{op}(n, {k}) + 1'
        elif relation == 'stream-field-distance':
            self.fields['k'] = f'packed = {k}'
            op = self.pick(['sign', 'abs'])
            original, other = f'{op}(n - k)', f'{op}(n - {k})'
        elif relation == 'stream-remainder':
            original, other = self.pick([('frac(n / 2)', '(n % 2) / 2'),
                                         ('(n * 3) % 2', 'n % 2'),
                                         ('grid_norm(n + 1, 2)', '1 + n % 2'),
                                         ('(n + 1) % 3', '(1 + n) % 3')])
        elif relation == 'stream-quotient':
            self.fields['k'] = 'packed = 2'
            original, other = 'int((n + 1) / k)', 'int((n + 1) / 2)'
        elif relation == 'stream-distance':
            original, other = f'abs(n - {k})', f'abs({k} - n)'
        elif relation == 'stream-parity':
            original, other = 'frac(n / 2) * 2', 'n % 2'
        else:
            raise ValueError(relation)
        self.body = ['loop {', draw, f'pause({original})', '}']
        case = self.finish()
        case.stop_limit = limit
        case.variants[relation] = case.source.replace(original, other)
        return case

    def build(self):
        if self.index % 43 == 42:
            return self.effect_pair(self.pick(EFFECT_RELATIONS))
        if self.index % 41 == 40:
            return self.context_pair(self.pick(CONTEXT_RELATIONS))
        if self.index % 37 == 36:
            return self.storage_pair(self.pick(STORAGE_RELATIONS))
        if self.index % 29 == 28:
            return self.dialogue_pair(self.pick(DIALOGUE_RELATIONS))
        if self.index % 127 == 126:
            return self.stream_pair(self.pick(STREAM_RELATIONS), full=True)
        # Use a separate deterministic sample so that ordinary templates
        # keep their previous random choices.
        if self.index % 31 == 30:
            return self.state_pair(self.pick(STATE_RELATIONS))
        if self.index % 19 == 18:
            return self.boundary_pair(self.pick(BOUNDARY_RELATIONS))
        if self.r.randrange(4) == 0:
            return self.paired()
        if self.r.randrange(4) == 0:
            self.interaction()
            return self.finish()
        if self.r.randrange(3) == 0:
            self.boundary_case()
            return self.finish()
        self.fields.update(x='counter 1..5', y='counter 1..5', r=f'packed = {self.digit()}')
        self.body += ['x = read()', 'y = read()']
        self.inputs += [self.digit(), self.digit()]
        options = ['branch', 'match', 'loop', 'while', 'prompt', 'bank', 'function',
                   'effect', 'decimal', 'power', 'raw', 'draw', 'bits', 'pause', 'arithmetic']
        kind = self.pick(options)
        if kind == 'bits' and self.r.randrange(5) == 0:
            kind = 'board'
        if kind == 'bank' and self.r.randrange(3) == 0:
            kind = 'indexed-input'
        if self.r.randrange(3) == 0:
            self.body.append(self.assign(1))
        self.step(kind)
        if kind != 'board' and self.r.randrange(3) == 0:
            second = self.pick(['pause', 'decimal', 'arithmetic', 'function'])
            if second != kind:
                self.step(second)
        if 'n' in self.fields:
            self.body.append('pause(n)')
        if kind == 'bank':
            self.body.append('pause(a[i])')
        if self.r.randrange(2):
            self.body.append('pause(r)')
        if kind in ('pause', 'decimal', 'function', 'arithmetic') and self.r.randrange(4) == 0:
            self.use('format')
            self.body.append(f'pause(x, y:0{self.pick([2, 3])})')
        depth = self.r.randint(1, 2 if kind in ('bits', 'bank', 'indexed-input', 'effect', 'while', 'loop') else 3)
        if kind == 'board':
            depth = 0
        tail = self.expr(depth)
        if 'r' not in re.findall(r'\w+', tail):
            tail = f'r {self.pick(["+", "-", "=="])} ({tail})'
        self.body.append(f'halt({tail})')
        return self.finish()

    def finish(self):
        lines = ['program Trial {', *self.boards, 'state {']
        lines += [f'  {k}: {v}' for k, v in self.fields.items()]
        lines += ['}', *self.functions.values(), *self.body, '}']
        return Case(self.index, '\n'.join(lines) + '\n', self.inputs, self.draws, sorted(self.features))


def generate(seed, index):
    return Builder(seed, index).build()


def alternate_inputs(case):
    """Revisit a generated boundary program with another legal keyboard path."""
    tags = set(case.features)
    if case.variants and case.inputs:
        # Keep the preconditions of the relation (e.g. k == x in a
        # partial prompt, or the literal copy of the position y).
        if tags & {'entered-negation', 'nested-tenths', 'quotient-bound', 'signed-factor'}:
            return replace(case, inputs=[str(-Decimal(case.inputs[0]))])
        if tags & {'indirect-store', 'indirect-flag', 'index-reload'}:
            return replace(case, inputs=[1 - case.inputs[0]])
        if 'returned-product' in tags:
            return replace(case, inputs=[str(-Decimal(n)) for n in case.inputs])
        if tags & {'signed-square', 'field-quotient'}:
            return replace(case, inputs=[str(-Decimal(case.inputs[0])), *case.inputs[1:]])
        if 'empty-after-erase' in tags:
            return replace(case, inputs=[case.inputs[0], 11 - case.inputs[1]])
        if 'branch-restore' in tags:
            return replace(case, inputs=[case.inputs[0], case.inputs[1] % 9 + 1])
        if 'guarded-effect' in tags:
            return replace(case, inputs=[1 - case.inputs[0], case.inputs[1]])
        if 'board-context' in tags:
            return replace(case, inputs=[*case.inputs[:2], 11 - case.inputs[2]])
        if 'bounded-prompt' in tags:
            return replace(case, inputs=[case.inputs[0] % 5 + 1, case.inputs[1]])
        if 'mask-variable-label' in tags:
            return replace(case, inputs=['8.2' if case.inputs[0] == '8.1' else '8.1'])
        if 'returned-alias' in tags:
            return replace(case, inputs=[3 - case.inputs[0]])
        if tags & set(STORAGE_RELATIONS):
            if 'small-square' in tags:
                return replace(case, inputs=[11 - n for n in case.inputs])
            if 'bounded-join' in tags:
                return replace(case, inputs=[case.inputs[0] % 5 + 1, case.inputs[1]])
            if 'mask-self' in tags:
                return replace(case, inputs=[3 - case.inputs[0]])
            if 'mask-key' in tags:
                return replace(case, inputs=['8.2' if case.inputs[0] == '8.1' else '8.1'])
            if 'clamp-key' in tags:
                mantissa, exponent = case.inputs[0].split('E')
                return replace(case, inputs=[f'{int(mantissa) % 9 + 1}E{exponent}'])
            if 'indirect-power' in tags:
                return replace(case, inputs=[-case.inputs[0]])
            if tags & {'input-gap', 'parameter-entry', 'width-scale'}:
                return replace(case, inputs=[case.inputs[0] % 9 + 1])
            return replace(case, inputs=[str(-Decimal(case.inputs[0])), *case.inputs[1:]])
        if tags & {'mixed-store', 'mixed-choice', 'mixed-slots'}:
            return replace(case, inputs=[3 - case.inputs[0]])
        if 'extended-order' in tags:
            return replace(case, inputs=[str(-Decimal(case.inputs[0])), *case.inputs[1:]])
        if 'fraction-limit' in tags:
            return replace(case, inputs=[case.inputs[0], case.inputs[1] % 5 + 1])
        if 'hidden-modulo' in tags or 'scale-chain' in tags or 'tiny-bound' in tags:
            return replace(case, inputs=[str(-Decimal(case.inputs[0]))])
        if tags & {'mask-all-slots', 'mask-indexed-write'}:
            return replace(case, inputs=[3 - case.inputs[0]])
        if tags & {'negated-product', 'equal-squares', 'square-base', 'hidden-part', 'tiny-dividend'}:
            return replace(case, inputs=[str(-Decimal(case.inputs[0]))])
        if 'cell-input' in tags:
            return replace(case, inputs=[11 if case.inputs[0] != 11 else 22])
        if tags & {'power-formula', 'power-subscript'}:
            return replace(case, inputs=[-2 if case.inputs[0] != -2 else -1])
        if tags & {'sign-square', 'repeat-square', 'clamp-square', 'sign-quotient'}:
            return replace(case, inputs=['1E-52'])
        slot = 0 if tags & {'digit-position', 'tiny-square', 'power-entry'} else -1
        inputs = list(case.inputs)
        inputs[slot] = 0 if Decimal(inputs[slot]) else 3
        return replace(case, inputs=inputs)
    if len(case.inputs) < 2:
        return None
    x, y = case.inputs[:2]
    draws = case.draws
    if 'match-word' in tags:
        # Cross the exponent boundary, in both comparison directions.
        inputs = [10, '9.9999999'] if Decimal(x) != 10 else ['9.9999999', 10]
    elif tags & {'joined-prompt', 'input-value', 'first-label', 'loop-input'}:
        # Flip the predecessor of a join and change which answer is truthy.
        inputs = [0 if Decimal(x) else 3, 0 if Decimal(y) else 4]
    elif 'exponent-entry' in tags:
        inputs = [x, str(-Decimal(y))]
    elif 'unary-proof' in tags:
        inputs = [x, '-0.5' if Decimal(y) >= 0 else '0.5']
    elif 'fraction-screen' in tags:
        inputs = [x, 0 if Decimal(y) else 99]
    elif 'mask-equality' in tags:
        inputs = [x, 1 if Decimal(y) != 1 else 2]
    elif tags & {'return-edge', 'literal-screen', 'ordered-takes'}:
        inputs = [0 if Decimal(x) else 1, 0 if Decimal(y) else 2]
    elif 'conditional-input' in tags:
        inputs = [0 if Decimal(x) else -1, y]
        if len(case.inputs) == 2:
            inputs.append('0.5')
    elif 'draw-path' in tags:
        inputs = [0 if Decimal(x) else 1, y]
        draws = ['0.4'] * (1 if Decimal(x) else 2)
    elif tags & {'cell', 'marks'}:
        inputs = [4, 4] if x != y else [1, 4]
    elif 'screen-width' in tags:
        inputs = [0 if x else 99, 9]
    elif 'fraction' in tags:
        inputs = [-4, 0] if Decimal(x) != -4 else ['10.3125', -1]
    elif 'remainder' in tags:
        inputs = [10, '9.9999995'] if x != 10 else [12345678, '1.25']
    elif tags & {'shared-input', 'raw-stack', 'hex-mask'}:
        inputs = ['-0.25', 0] if Decimal(x) >= 0 else [0, -4]
    else:
        return None
    return replace(case, inputs=inputs, draws=draws)


def pair_key(case, variant):
    return case.source, variant, tuple(case.inputs), tuple(case.draws)


def required_pairs(seed, quota, attempts=None):
    """Count distinct dialogues, including the variant and actual inputs."""
    index, seen = 0, set()
    for _ in range(quota):
        for name in (*RANDOM_RELATIONS, *FLOW_RELATIONS, *INTERACTIONS,
                     *VALUE_RELATIONS, *BOUNDARY_RELATIONS, *STATE_RELATIONS,
                     *DIALOGUE_RELATIONS, *STREAM_RELATIONS, *STORAGE_RELATIONS,
                     *CONTEXT_RELATIONS, *EFFECT_RELATIONS):
            for attempt in range(max(256, 8 * quota)):
                builder = Builder(seed, index)
                index += 1
                case = (builder.paired(name) if name in RANDOM_RELATIONS else
                        builder.flow_pair(name) if name in FLOW_RELATIONS else
                        builder.interaction_pair(name) if name in INTERACTIONS else
                        builder.value_pair(name) if name in VALUE_RELATIONS else
                        builder.dialogue_pair(name) if name in DIALOGUE_RELATIONS else
                        builder.stream_pair(name) if name in STREAM_RELATIONS else
                        builder.storage_pair(name) if name in STORAGE_RELATIONS else
                        builder.effect_pair(name) if name in EFFECT_RELATIONS else
                        builder.context_pair(name) if name in CONTEXT_RELATIONS else
                        builder.state_pair(name) if name in STATE_RELATIONS else
                        builder.boundary_pair(name))
                if attempts is not None:
                    attempts.update(case.variants.keys())
                keys = {(rule, pair_key(case, variant)) for rule, variant in case.variants.items()}
                if seen.isdisjoint(keys):
                    seen.update(keys)
                    yield case
                    break
            else:
                raise ValueError(f'{name}: exhausted distinct cases before quota {quota}')


def corpus(seed, count, exclude=()):
    seen = set(exclude)
    index = 0
    while count:
        case = generate(seed, index)
        index += 1
        key = shape(case.source)
        if key in seen:
            continue
        seen.add(key)
        count -= 1
        yield case
