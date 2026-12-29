"""Small-step observables for MK-Pro source. State is lexical, not register based."""
from dataclasses import dataclass
from decimal import Decimal as D, localcontext
from .decimal61 import Unsupported, number, binary, builtin, add, mask_display
from .syntax import parse


DISPLAY_CHARACTERS = str.maketrans({
    'C': 'С', 'D': 'Г', 'G': 'Г', 'E': 'Е', 'B': 'L', 'В': 'L', 'Л': 'L',
    'O': '0', 'О': '0', '.': ',', '–': '-', '—': '-',
})


def assigned_fields(body, resolve=None):
    """Conservative source-level write set, including indirect bank writes."""
    for s in body:
        if s[0] in ('set', 'raw'):
            targets = [s[2]] if s[0] == 'set' else [target for _, target in s[2]]
            for target in targets:
                slot = None
                if target[0] == 'index' and target[2][0] == 'number':
                    slot = number(target[2][1])
                elif target[0] == 'index' and resolve:
                    slot = resolve(target[2])
                while target[0] in ('member', 'index'):
                    target = target[1]
                yield target[1], slot
        elif s[0] in ('while', 'for'):
            if s[0] == 'for':
                yield s[1], None
            yield from assigned_fields(s[-1], resolve)
        elif s[0] == 'if':
            for branch in s[3:]:
                yield from assigned_fields(branch, resolve)
        elif s[0] == 'match':
            for _, branch in s[2]:
                yield from assigned_fields(branch, resolve)


class Transfer(Exception):
    def __init__(self, kind, value=None):
        self.kind, self.value = kind, value


@dataclass
class Stop:
    kind: str
    display: D | str | None
    answer: D | None = None
    draws: int = 0

    def key(self):
        if self.answer is None:
            return '_'
        value = abs(self.answer)
        sign = '-' if self.answer < 0 else ''
        digits = format(value, 'f')
        # A leading zero takes one of the eight entry positions. Enter
        # longer decimals via ВП, changing each sign after its digits.
        if len(digits.replace('.', '')) > 8:
            exponent = value.adjusted()
            return (format(value.scaleb(-exponent), 'f') + sign + 'E' +
                    str(abs(exponent)) + ('-' if exponent < 0 else ''))
        return digits + sign


@dataclass
class Board:
    xs: range
    ys: range

    def xy(self, cell):
        if len(self.xs) == 1:
            return self.xs.start, int(cell)
        if len(self.ys) == 1:
            return int(cell), self.ys.start
        return int(cell) % 10, int(cell) // 10

    def positions(self):
        for y in self.ys:
            for x in self.xs:
                yield D(y if len(self.xs) == 1 else x if len(self.ys) == 1 else y * 10 + x)


@dataclass
class Cells:
    domain: Board
    marked: set

    def count(self, kind, cell):
        x, y = self.domain.xy(cell)
        offsets = [(u - x, v - y) for u, v in map(self.domain.xy, self.marked)]
        if kind == 'neighbor_count':
            return D(sum(max(abs(dx), abs(dy)) == 1 for dx, dy in offsets))
        if min(len(self.domain.xs), len(self.domain.ys)) == 1:
            return D(len(offsets))
        if max(len(self.domain.xs), len(self.domain.ys)) <= 4:
            return D(max(sum(dx * a == dy * b for dx, dy in offsets)
                         for a, b in ((1, 0), (0, 1), (1, 1), (1, -1))))
        return D(sum(not dx or not dy or abs(dx) == abs(dy) for dx, dy in offsets))


class Interpreter:
    def __init__(self, source, inputs=(), *, draws=(), stack=None, steps=10000, max_stops=None):
        self.p = parse(source)
        if self.p.precision is not None and self.p.precision != 8:
            raise Unsupported('extended precision needs a multiword reference')
        self.inputs = iter(inputs)
        self.draws = iter(draws)
        self.stack = {k: number(v) for k, v in (stack or {}).items()}
        self.remaining = steps
        self.limit = max_stops
        self.stops = []
        self.previews = []
        self.trace = []
        self.state, self.locals, self.constants, self.bounds = {}, {}, {}, {}
        self.pending = False
        self.guarded_prompt = None
        self.draw_count = 0
        self.written = self.write_set()

    def write_set(self, resolve=None):
        writes = set(assigned_fields(self.p.body, resolve))
        for params, body in self.p.functions.values():
            writes.update((key, slot) for key, slot in assigned_fields(body) if key not in params)
        return writes

    def fixed_selector(self, expr):
        # Resolve only an immutable, initialized slot. Never re-evaluate
        # an index, especially one consuming keyboard or generator input.
        if (expr[0] == 'index' and expr[1][0] == 'name' and expr[2][0] == 'number'
                and isinstance(self.state.get(expr[1][1]), dict) and self.fixed_exponent(expr)):
            return self.state[expr[1][1]].get(number(expr[2][1]))
        return None

    def tick(self):
        self.remaining -= 1
        if self.remaining < 0:
            raise TimeoutError('reference step limit')

    def name(self, key):
        if key in self.locals:
            return self.locals[key]
        if key in self.state:
            return self.state[key]
        if key not in self.constants:
            if key not in self.p.constants:
                raise ValueError(f'unknown variable {key}')
            self.constants[key] = self.value(self.p.constants[key])
        return self.constants[key]

    def initialize(self, decl, index=None):
        kind, bank, params, limits, init = decl
        if kind == 'group':
            return {i: {k: self.initialize(member) for k, member in init.items()}
                    for i in self.indices(params[0])}
        if bank is not None and index is None:
            return {i: self.initialize(decl, j) for j, i in enumerate(self.indices(bank))}
        if kind in ('cells', 'coord_list'):
            domain = self.name(params[0][1])
            if not isinstance(domain, Board):
                return self.value(init) if init else D(0)
            cells = Cells(domain, set())
            if init and init[:2] == ('call', 'random_unique'):
                count = int(self.value(init[2][0] if init[2] else params[1]))
                available = list(domain.positions())
                if not 0 <= count <= len(available):
                    raise ValueError('population outside board')
                if kind == 'coord_list':
                    while len(cells.marked) < count:
                        cells.marked.add(self.random([domain]))
                else:
                    for n, pos in enumerate(available):
                        left = len(available) - n
                        if self.random([D(left)]) < count - len(cells.marked):
                            cells.marked.add(pos)
            elif kind == 'coord_list' and init and init[:2] == ('call', 'random'):
                cells.marked.update(self.random([domain]) for _ in range(int(self.value(params[1]))))
            elif init and self.value(init) != 0:
                raise Unsupported('packed random board population')
            return cells
        if init is None:
            return D(0)
        if init[0] == 'list':
            init = init[1][index]
        return self.value(init)

    def indices(self, node):
        a, b = self.value(node)
        return range(int(a), int(b) + 1)

    def address(self, node):
        if node[0] == 'name':
            return (self.locals if node[1] in self.locals else self.state), node[1]
        if node[0] == 'index':
            bank, i = self.value(node[1]), self.value(node[2])
            if i != int(i) or int(i) not in bank:
                raise IndexError(i)
            return bank, int(i)
        if node[0] == 'member':
            return self.value(node[1]), node[2]
        raise ValueError(f'not a location {node}')

    def fixed_exponent(self, e, bindings=(), active=()):
        """A numeric input with value 2 still uses general F x^y."""
        if e[0] == 'number':
            return True
        if e[0] == 'name' and e[1] in bindings:
            return bindings[e[1]]
        if e[0] == 'unary':
            return self.fixed_exponent(e[2], bindings, active)
        if e[0] == 'binary':
            return all(self.fixed_exponent(arg, bindings, active) for arg in e[2:])
        if e[0] == 'call' and e[1] in self.p.functions:
            params, body = self.p.functions[e[1]]
            if (e[1] in active or len(params) != len(e[2]) or
                    len(body) != 1 or body[0][0] != 'return'):
                return False
            # Arguments are evaluated by value(), even when ignored by the
            # formula. Only formals used by the result affect its constancy.
            fixed = {name: self.fixed_exponent(arg, bindings, active)
                     for name, arg in zip(params, e[2])}
            return self.fixed_exponent(body[0][1], fixed, (*active, e[1]))
        if e[0] == 'call' and e[1] in ('abs', 'int', 'sqr') and len(e[2]) == 1:
            return self.fixed_exponent(e[2][0], bindings, active)
        slot = None
        if e[0] == 'index' and self.fixed_exponent(e[2], bindings, active):
            selector = e[2]
            if selector[0] == 'number':
                slot = number(selector[1])
            elif selector[0] == 'name' and selector[1] not in bindings:
                # The fixed selector has already been evaluated. Never
                # repeat an expression or guess an argument's binding.
                slot = self.state.get(selector[1], self.constants.get(selector[1]))
            e = e[1]
        if e[0] != 'name' or e[1] in self.locals:
            return False
        key = e[1]
        if key in self.p.constants:
            return True
        if key not in self.p.fields:
            return False
        # An unknown subscript may alias any element. A write to a
        # distinct literal slot leaves a known exponent intact.
        if any(name == key and (slot is None or write in (None, slot))
               for name, write in self.written):
            return False
        kind, _, _, _, init = self.p.fields[key]
        if kind not in ('packed', 'counter', 'flag') or not init:
            return False
        values = init[1] if init[0] == 'list' else [init]
        return all(v[0] == 'number' or (v[0] == 'name' and v[1] in self.p.constants) or
                   (v[0] == 'unary' and v[1] == '-' and v[2][0] == 'number') for v in values)

    def operation(self, op, left, right, rhs):
        if op in ('^', '**') and not self.fixed_exponent(rhs):
            raise Unsupported('runtime exponent uses F x^y, which requires a hardware oracle')
        return binary(op, left, right)

    def value(self, node):
        kind = node[0]
        if kind == 'number':
            return number(node[1])
        if kind == 'string':
            return node[1]
        if kind == 'name':
            return self.name(node[1])
        if kind == 'domain':
            value = self.value(node[1])
            if value not in self.value(node[2]):
                raise ValueError('stack input outside declared domain')
            return value
        if kind == 'list':
            return [self.value(x) for x in node[1]]
        if kind == 'member' and node[1] == ('name', 'stack'):
            return self.stack[node[2]]
        if kind == 'member' and node[2] == 'floor' and node[1][0] == 'name':
            field = self.p.fields[node[1][1]]
            encoding = self.name(field[2][0][1])
            return D(int(self.value(node[1]) / (1 if encoding == 'packed_decimal_zero_run' else 100)))
        if kind in ('index', 'member'):
            store, key = self.address(node)
            return store[key]
        if kind == 'unary':
            value = self.value(node[2])
            if node[1] == '!':
                return D(int(not value))
            return -value if node[1] == '-' else value
        if kind == 'binary':
            op, lhs, rhs = node[1:]
            left = self.value(lhs)
            if op in ('&&', '||'):
                if bool(left) == (op == '||'):
                    return D(int(bool(left)))
                # A read guarded by this operand needs its own stop. If
                # the operand is pure, a subsequent unconditional read can
                # still take the answer on the preceding pause.
                previous = self.guarded_prompt
                self.guarded_prompt = len(self.stops)
                try:
                    return D(int(bool(self.value(rhs))))
                finally:
                    self.guarded_prompt = previous
            right = self.value(rhs)
            if op == '..':
                return left, right
            if op == 'in':
                if not isinstance(right, Cells):
                    raise Unsupported('encoded board membership')
                return D(int(left in right.marked))
            return self.operation(op, left, right, rhs)
        if kind == 'range_draw':
            self.tick()
            return self.random([self.value(node[1])])
        if kind == 'call':
            return self.call(node[1], node[2])
        raise Unsupported(kind)

    def draw(self):
        try:
            v = number(next(self.draws))
        except StopIteration:
            raise Unsupported('supply the random draw stream explicitly') from None
        if not 0 <= v < 1:
            raise ValueError('draw must be in [0,1)')
        self.draw_count += 1
        self.trace.append(('draw', v))
        return v

    def random(self, args):
        value = self.draw()
        if not args:
            return value
        if len(args) in (2, 3):
            # The third argument seeds the hardware draw. Here the sample
            # is supplied explicitly, and its scaling is unchanged.
            lo, hi = args[:2]
            return add(lo, binary('*', value, add(hi, -lo)))
        if len(args) != 1:
            raise ValueError('random expects at most three arguments')
        span = args[0]
        if isinstance(span, tuple):
            lo, hi = span
            return lo + int(value * (hi + 1 - lo))
        if isinstance(span, Board):
            choices = list(span.positions())
            return choices[int(value * len(choices))]
        return binary('*', span, value)

    def persist_across_stop(self):
        # A tiny intermediate can still be used by the next ALU operation.
        # Spilling it to a register and recalling it after a stop yields 0.
        def spill(fields):
            for key, word in fields.items():
                if isinstance(word, dict):
                    spill(word)
                elif isinstance(word, D) and word and word.adjusted() < -99:
                    fields[key] = D(0)
        spill(self.state)
        spill(self.locals)

    def call(self, name, nodes):
        self.tick()
        if name in ('pause', 'halt', 'preview'):
            display = self.display(nodes)
            if name == 'preview':
                self.previews.append(display)
                return
            self.stops.append(Stop(name, display, draws=self.draw_count))
            self.pending = name == 'pause'
            if name == 'halt':
                raise Transfer('halt')
            self.persist_across_stop()
            if self.limit and len(self.stops) >= self.limit:
                raise Transfer('limit')
            return
        args = [self.value(e) for e in nodes]
        if name in self.p.functions:
            params, body = self.p.functions[name]
            previous = self.locals
            self.locals = dict(zip(params, args, strict=True))
            entry_stops = len(self.stops)
            try:
                self.block(body)
            except Transfer as t:
                if t.kind != 'return':
                    raise
                # A return expression can consume its own pause. A later
                # caller read cannot. A pure call leaves the caller's
                # pre-existing prompt available to its next argument.
                if len(self.stops) > entry_stops:
                    self.pending = False
                return t.value
            finally:
                self.locals = previous
            return
        name = name.lower()
        if name in ('read', 'entered'):
            if not self.pending or len(self.stops) == self.guarded_prompt:
                if name == 'entered':
                    raise Unsupported('manual single-step input without a prompt')
                self.persist_across_stop()
                self.stops.append(Stop('read', None, draws=self.draw_count))
            self.pending = False
            try:
                answer = number(next(self.inputs))
            except StopIteration:
                raise ValueError('missing keyboard input') from None
            self.stops[-1].answer = answer
            self.trace.append(('input', answer))
            return answer
        if name == 'pow' and len(args) == 2:
            return self.operation('^', *args, nodes[1])
        if name == 'random':
            return self.random(args)
        if name in ('line_count', 'neighbor_count'):
            return args[0].count(name, args[1])
        if name == 'cell_at' and args[0] == 'corridor_plan':
            return builtin('digit_at', [self.name('plan'), args[1]])
        return builtin(name, args)

    @staticmethod
    def correlate_formals(formula, params, args):
        # Rename equal scalar parameters within the callee's scope. Never
        # substitute the caller's names or equate two independent calls.
        if any(arg[0] not in ('name', 'number') for arg in args):
            return formula
        first, aliases = {}, {}
        for param, arg in zip(params, args):
            if arg[0] == 'name':
                aliases[param] = first.setdefault(arg[1], param)

        def rename(node):
            if isinstance(node, list):
                return [rename(part) for part in node]
            if not isinstance(node, tuple):
                return node
            if node[0] == 'name':
                return 'name', aliases.get(node[1], node[1])
            return tuple(rename(part) for part in node)
        return rename(formula)

    def bounds_of(self, e, env=None):
        env = self.bounds if env is None else env
        if e[0] == 'number' or (e[0] == 'name' and e[1] in self.p.constants):
            x = self.value(e)
            if not isinstance(x, D):
                return None
            return x, x
        if e[0] == 'name':
            return env.get(e[1])
        if e[0] == 'index':
            return self.bounds_of(e[1], env)
        if e[0] == 'unary':
            if e[1] == '!':
                return 0, 1
            arg = self.bounds_of(e[2], env)
            if arg:
                return (-arg[1], -arg[0]) if e[1] == '-' else arg
        if e[0] == 'binary':
            if e[1] in ('==', '!=', '>', '>=', '<', '<=', 'in', '&&', '||'):
                return (0, 1)
            a, b = self.bounds_of(e[2], env), self.bounds_of(e[3], env)
            if (e[1] == '-' and a and b and e[2] == e[3] and e[2][:2] == ('binary', '*') and
                    all(t[0] in ('number', 'name') for t in e[2][2:])):
                return 0, 0
            def stable(t):
                return t[0] in ('number', 'name') or (t[0] == 'index' and
                       stable(t[1]) and stable(t[2]))
            if e[1] == '-' and stable(e[3]) and a and b:
                if e[2] == e[3]:
                    return 0, 0
                if e[2][:2] == ('binary', '*') and max(map(abs, a)) < 100000000:
                    for j in (2, 3):
                        factor = e[2][5-j]
                        if e[2][j] == e[3] and factor[0] == 'number':
                            k = D(factor[1]) - 1
                            if int(k) == k:
                                return tuple(sorted(k * x for x in b))
                if (e[2][:2] == ('binary', '+') and max(map(abs, a)) < 100000000
                        and all(stable(x) for x in e[2][2:])):
                    for j in (2, 3):
                        if e[2][j] == e[3]:
                            return self.bounds_of(e[2][5-j], env)
            if e[1] == '%' and a and min(a) >= 0 and b and min(b) > 0:
                return 0, min(max(a), max(b) - 1)
            if a and b and (e[1] in ('+', '-', '*') or
                            (e[1] == '/' and not (b[0] <= 0 <= b[1])) or
                            (e[1] in ('^', '**') and b[0] == b[1] and 0 <= b[0] <= 8)):
                corners = [binary(e[1], D(x), D(y)) for x in a for y in b]
                if e[1] in ('^', '**') and a[0] < 0 < a[1]:
                    corners.append(D(0))
                return min(corners), max(corners)
        if e[0] == 'range_draw':
            lo, hi = (self.bounds_of(node, env) for node in e[1][2:])
            return (lo[0], hi[1]) if lo and hi else None
        if e[0] == 'call':
            if e[1] in self.p.functions:
                params, body = self.p.functions[e[1]]
                if len(body) == 1 and body[0][0] == 'return':
                    scope = {k: self.bounds_of(v, env) for k, v in zip(params, e[2])}
                    formula = self.correlate_formals(body[0][1], params, e[2])
                    return self.bounds_of(formula, {**self.bounds, **scope})
                return None
            e = ('call', e[1].lower(), e[2])
            if e[1] in ('min', 'max'):
                a, b = (self.bounds_of(node, env) for node in e[2])
                if a and b:
                    choose = min if e[1] == 'min' else max
                    return choose(a[0], b[0]), choose(a[1], b[1])
            if e[1] == 'digit_add':
                a, pos, delta = (self.bounds_of(node, env) for node in e[2])
                if a and pos and delta and 1 <= pos[0] <= pos[1] <= 8:
                    offsets = [d * 10 ** (int(i) - 1) for d in delta for i in pos]
                    return a[0] + min(offsets), a[1] + max(offsets)
            if e[1] in ('digit_at', 'bit_has'):
                return 0, 9
            if e[1] in ('abs', 'int', 'sqr'):
                arg = self.bounds_of(e[2][0], env)
                if arg:
                    endpoints = [builtin(e[1], [D(x)]) for x in arg]
                    if arg[0] < 0 < arg[1]:
                        endpoints.append(D(0))
                    return min(endpoints), max(endpoints)
            if e[1] == 'sum':
                if len(e[2]) == 3 and e[2][-1][:2] == ('unary', '-'):
                    lhs = ('binary', '+', *e[2][:2])
                    return self.bounds_of(('binary', '-', lhs, e[2][-1][2]), env)
                args = [self.bounds_of(node, env) for node in e[2]]
                if args and all(args):
                    return tuple(builtin('sum', list(map(D, side))) for side in zip(*args))
            if e[1] == 'random' and e[2] and e[2][0][:2] == ('binary', '..'):
                lo, hi = (self.bounds_of(node, env) for node in e[2][0][2:])
                if lo and hi:
                    return lo[0], hi[1]
            if e[1] == 'digit_set':
                a, b = (self.bounds_of(node, env) for node in e[2][:2])
                if a and b:
                    return 0, 10 ** max(len(str(int(a[1]))), int(b[1])) - 1
            if e[1] in ('grid_norm', 'grid_wrap'):
                width = self.bounds_of(e[2][1], env) if len(e[2]) == 2 else (4, 4)
                if width:
                    return 1, width[1]
        return None

    def display(self, fields):
        if not fields:
            return None
        if len(fields) == 1 and fields[0][0] != 'width':
            value = self.value(fields[0])
            if isinstance(value, tuple) and len(value) == 7:
                return mask_display(value)
            if isinstance(value, str):
                line = value.translate(DISPLAY_CHARACTERS).strip()
                if line.count(',') > 1:
                    raise Unsupported('multiple display points')
                return '0' + line if line.startswith(',') else line
            if isinstance(value, D) and value and value.adjusted() < -99:
                return D(0)  # Only the screen loses the hidden order.
            return value
        parts = []
        for field in fields:
            spec = None
            if field[0] == 'width':
                _, field, spec = field
            x = self.value(field)
            if isinstance(x, str):
                parts.append(x.translate(DISPLAY_CHARACTERS))
                continue
            bounds = self.bounds_of(field)
            # Only explicit zero padding preserves a leading integer zero.
            # An inferred width reserves columns after a preceding field.
            if spec:
                width = int(spec)
            elif parts and bounds:
                width = len(str(int(max(map(abs, bounds)))))
            else:
                width = 1
            parts.append(str(int(x)).rjust(width, ' ' if spec and not spec.startswith('0') else '0'))
        line = ''.join(parts).strip()
        if line.count(',') > 1:
            raise Unsupported('multiple display points')
        if line.startswith(','):
            line = '0' + line
        first = fields[0]
        if first[0] != 'string' and not (first[0] == 'width' and first[2].startswith('0')):
            line = line.lstrip('0 ') or '0'
            if line.startswith(','):
                line = '0' + line
        if line.count(',') == 1 and line.replace(',', '').isdigit() and not any(
                field[0] == 'width' for field in fields):
            return number(line.replace(',', '.'))
        # Leading zeros, text, spaces and an explicit radix point are
        # part of a composed screen. Decimal equality would discard them.
        return D(line) if line.isdigit() and (len(line) == 1 or line[0] != '0') else line

    def ends_in_prompt(self, body, seen=()):
        if not body:
            return False
        s = body[-1]
        if s[0] == 'if':
            return all(self.ends_in_prompt(branch, seen) for branch in s[3:])
        if s[0] == 'match':
            return any(not labels for labels, _ in s[2]) and all(
                self.ends_in_prompt(branch, seen) for _, branch in s[2])
        if s[0] != 'call':
            return False
        if s[1] == 'pause':
            return True
        if s[1] in self.p.functions and s[1] not in seen:
            return self.ends_in_prompt(self.p.functions[s[1]][1], seen + (s[1],))
        return False

    def block(self, body):
        for s in body:
            self.tick()
            kind = s[0]
            old_stops = len(self.stops)
            if kind == 'call':
                self.call(s[1], s[2])
            elif kind == 'set':
                _, op, target, rhs = s
                store, key = self.address(target)
                old = store.get(key)
                value = self.value(rhs)
                if op != '=' and isinstance(old, Cells):
                    if op not in ('+=', '-='):
                        raise ValueError('invalid set operation')
                    (old.marked.add if op == '+=' else old.marked.discard)(value)
                else:
                    store[key] = value if op == '=' else self.operation(op[:-1], old, value, rhs)
            elif kind == 'if':
                condition = bool(self.value(s[1])) != s[2]
                self.pending = False
                self.block(s[3] if condition else s[4])
            elif kind == 'match':
                selector = self.value(s[1])
                # The first label is mandatory. Later labels and all
                # branch bodies are conditional and need their own prompt.
                for labels, branch in s[2]:
                    matched = not labels
                    for label in labels:
                        matched = self.matches(selector, self.value(label))
                        self.pending = False
                        if matched:
                            break
                    if matched:
                        self.pending = False
                        self.block(branch)
                        break
            elif kind in ('for', 'while'):
                self.loop(s)
            elif kind in ('break', 'continue', 'return'):
                raise Transfer(kind, self.value(s[1]) if kind == 'return' else None)
            elif kind == 'raw':
                self.raw(s)
            else:
                raise Unsupported(kind)
            self.pending = self.pending and len(self.stops) > old_stops and self.ends_in_prompt([s])

    @staticmethod
    def matches(value, label):
        if isinstance(label, tuple) and len(label) == 2:
            return value == int(value) and label[0] <= value <= label[1]
        return value == label

    def loop(self, s):
        if s[0] == 'for':
            _, name, start, end, stride, body = s
            store = self.locals if name in self.locals else self.state
            store[name] = self.value(start)
            step = self.value(stride)
            if not step:
                raise ValueError('zero loop step')
        while True:
            self.tick()
            self.pending = False
            if s[0] == 'for':
                if not binary('<=' if step > 0 else '>=', store[name], self.value(end)):
                    break
            elif not self.value(s[1]):
                break
            try:
                self.block(s[-1])
            except Transfer as t:
                if t.kind == 'break':
                    break
                if t.kind != 'continue':
                    raise
            if s[0] == 'for':
                store[name] = add(store[name], step)

    def raw(self, stmt):
        _, sources, outputs, commands = stmt
        slots = {slot: self.value(node) for slot, node in sources}
        values = [slots.get(k) for k in ('X', 'Y', 'Z', 'T')]
        for command in commands:
            x, y, z, t = values
            if command in ('+', '-', '*', '/'):
                values = [binary(command, y, x), z, t, t]
            elif command in ('<->', '↔'):
                values = [y, x, z, t]
            elif command in ('В↑', 'B↑'):
                values = [x, x, y, z]
            elif command in ('Freverse', 'F⟳'):
                values = [y, z, t, x]
            elif command in ('КИНВ', 'KИНВ'):
                values[0] = builtin('bit_not', [x])
            elif command in ('Fx^2', 'Fx²'):
                values[0] = binary('*', x, x)
            else:
                raise Unsupported(f'raw command {command}')
        for slot, target in outputs:
            store, key = self.address(target)
            store[key] = values['XYZT'.index(slot)]

    def run(self):
        with localcontext() as ctx:
            ctx.prec = 48
            for key, params in self.p.boards.items():
                self.state[key] = (Board(*map(self.indices, params)) if len(params) == 2
                                   else params[0][1])
            for name, decl in self.p.fields.items():
                self.state[name] = self.initialize(decl)
                if decl[3]:
                    self.bounds[name] = tuple(map(int, self.value(decl[3])))
                elif decl[0] == 'flag':
                    self.bounds[name] = (0, 1)
            if self.written and any(d[1] for d in self.p.fields.values()):
                self.written = self.write_set(self.fixed_selector)
            try:
                self.block(self.p.body)
            except Transfer as t:
                if t.kind not in ('halt', 'limit'):
                    raise ValueError(f'unexpected {t.kind}') from None
            return self
