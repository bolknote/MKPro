"""Independent MK-Pro lexer and Pratt parser. No compiler JSON or lowered AST."""
from dataclasses import dataclass, field
import json
import re


class SourceError(ValueError):
    pass


TOKEN = re.compile(
    r'(?://|#)[^\n]*|"(?:[^"\\]|\\.)*"|[ \t\r]+|\n|'
    r'(?:\d+(?:\.(?!\.)\d*)?|\.\d+)(?:[Ee][+-]?\d+)?|'
    # Only a statement can end in a postfix update. In an expression
    # a--b is subtraction followed by negation and --a is double negation.
    r'[^\W\d]\w*|\*\*=?|\.\.|=>|->|==|!=|>=|<=|&&|\|\||'
    r'(?:\+\+|--)(?=[ \t\r]*(?://|#|\n|}|$))|[-+*/%^]=|.'
)
PRIORITY = {'..': 1, '||': 2, '&&': 3, '==': 4, '!=': 4, '<': 4, '>': 4,
            '<=': 4, '>=': 4, 'in': 4, '+': 5, '-': 5, '*': 6, '/': 6,
            '%': 6, '^': 8, '**': 8}


@dataclass
class Program:
    name: str
    constants: dict = field(default_factory=dict)
    fields: dict = field(default_factory=dict)
    boards: dict = field(default_factory=dict)
    functions: dict = field(default_factory=dict)
    body: list = field(default_factory=list)
    angle: str = 'grd'
    precision: int | None = None


class Parser:
    def __init__(self, source):
        self.tokens = []
        self.i = 0
        line = 1
        depth = 0
        for match in TOKEN.finditer(source):
            t = match[0]
            if t == '\n':
                if not depth and self.tokens and self.tokens[-1][0] not in (
                        *PRIORITY, '=', '+=', '-=', '*=', '/=', '%=', '^=', '**=', ',', '=>'):
                    self.tokens.append(('\n', line))
                line += 1
            elif not t.isspace() and not t.startswith(('//', '#')):
                depth += int(t in ('(', '[')) - int(t in (')', ']'))
                self.tokens.append((t, line))
        self.tokens.append(('', line))

    @property
    def token(self):
        return self.tokens[self.i][0]

    def error(self, message):
        raise SourceError(f"line {self.tokens[self.i][1]}: {message}, got {self.token!r}")

    def take(self, expected=None):
        value = self.token
        if not value or (expected is not None and value != expected):
            self.error(f'expected {expected!r}')
        self.i += 1
        return value

    def eat(self, value):
        if self.token != value:
            return False
        self.i += 1
        return True

    def lines(self):
        while self.eat('\n'):
            pass

    def name(self):
        if not self.token.isidentifier():
            self.error('identifier expected')
        return self.take()

    def items(self, closing, parse_item):
        values = []
        while not self.eat(closing):
            values.append(parse_item())
            if self.token != closing:
                self.take(',')
        return values

    def argument(self):
        expr = self.expr()
        if self.eat(':'):
            return ('width', expr, self.take())
        return expr

    def expr(self, minimum=1):
        first = self.i
        atom = self.take()
        if atom in ('!', '-', '+'):
            left = ('unary', atom, self.expr(7))
        elif atom == '(':
            left = self.expr()
            self.take(')')
        elif atom in ('[', '{'):
            left = ('list', self.items(']' if atom == '[' else '}', self.expr))
        elif atom.startswith('"'):
            left = ('string', json.loads(atom))
        elif atom[0].isdigit() or atom.startswith('.'):
            left = ('number', atom)
        elif atom.isidentifier():
            if self.eat('('):
                args = self.items(')', self.argument)
                # The range spelling binds before ordinary function lookup.
                if atom == 'random' and len(args) == 1 and args[0][:2] == ('binary', '..'):
                    left = ('range_draw', args[0])
                else:
                    left = ('call', atom, args)
            else:
                left = ('name', atom)
                while self.token in ('.', '['):
                    if self.eat('.'):
                        left = ('member', left, self.name())
                    else:
                        self.take('[')
                        left = ('index', left, self.expr())
                        self.take(']')
        else:
            self.error(f'unexpected operand {atom!r}')
        while PRIORITY.get(self.token, 0) >= minimum:
            op = self.take()
            right = self.expr(PRIORITY[op] + (op not in ('^', '**')))
            # !x in cells negates membership. Parentheses in (!x) in cells
            # deliberately end the prefix before the membership operator.
            negations = 0
            if op == 'in':
                while self.tokens[first + negations][0] == '!' and left[:2] == ('unary', '!'):
                    left = left[2]
                    negations += 1
            left = ('binary', op, left, right)
            for _ in range(negations):
                left = ('unary', '!', left)
        return left

    def block(self):
        self.lines()
        self.take('{')
        body = []
        self.lines()
        while not self.eat('}'):
            body.append(self.statement())
            self.lines()
        return body

    def raw(self):
        self.take('{')
        inputs, outputs, commands = [], [], []
        self.lines()
        while not self.eat('}'):
            section = self.name()
            if section == 'code':
                self.take('{')
                self.lines()
                while not self.eat('}'):
                    commands.append(self.command())
                    self.lines()
            elif section == 'takes':
                while True:
                    slot = self.name()
                    self.take('=')
                    inputs.append((slot, self.expr()))
                    if not self.eat(','):
                        break
            elif section == 'returns':
                while True:
                    slot = self.name()
                    self.take('->')
                    outputs.append((slot, self.expr()))
                    if not self.eat(','):
                        break
            elif section in ('clobbers', 'preserves'):
                self.command()
            else:
                self.error('unknown raw contract')
            self.lines()
        return ('raw', inputs, outputs, commands)

    def command(self):
        parts = []
        # A raw arithmetic opcode ends its own physical line even when
        # expression tokenization treated the newline as a continuation.
        line = self.tokens[self.i][1]
        while self.token not in ('\n', '}') and self.tokens[self.i][1] == line:
            parts.append(self.take())
        return ''.join(parts)

    def field_update(self):
        return self.token and self.tokens[self.i + 1][0] in (
            '=', '+=', '-=', '*=', '/=', '%=', '^=', '**=', '++', '--', '[')

    def statement(self):
        if self.field_update():
            return self.assignment_or_call()
        if self.token in ('if', 'unless'):
            inverted = self.take() == 'unless'
            condition = self.expr()
            yes, no = self.block(), []
            self.lines()
            if self.eat('else'):
                self.lines()
                no = self.block() if self.token == '{' else [self.statement()]
            return ('if', condition, inverted, yes, no)
        if self.eat('match'):
            selector = self.expr()
            self.take('{')
            self.lines()
            arms = []
            while not self.eat('}'):
                labels = [] if self.eat('otherwise') else self.items('=>', self.expr)
                if not labels:
                    self.take('=>')
                self.lines()
                arms.append((labels, self.block() if self.token == '{' else [self.statement()]))
                self.lines()
            return ('match', selector, arms)
        if self.eat('for'):
            name = self.name()
            self.take('in')
            bounds = self.expr()
            if bounds[:2] != ('binary', '..'):
                self.error('loop range expected')
            step = self.expr() if self.eat('step') else ('number', '1')
            return ('for', name, *bounds[2:], step, self.block())
        if self.token in ('loop', 'while'):
            kind = self.take()
            return ('while', self.expr() if kind == 'while' else ('number', '1'), self.block())
        if self.token in ('break', 'continue'):
            return (self.take(),)
        if self.eat('return'):
            return ('return', self.expr())
        if self.eat('raw'):
            return self.raw()
        return self.assignment_or_call()

    def assignment_or_call(self):
        target = self.expr()
        if target[0] == 'call':
            return target
        if self.token in ('++', '--'):
            return ('set', self.take()[0] + '=', target, ('number', '1'))
        if self.token not in ('=', '+=', '-=', '*=', '/=', '%=', '^=', '**='):
            self.error('assignment expected')
        return ('set', self.take(), target, self.expr())

    def fields(self):
        fields = {}
        self.take('{')
        self.lines()
        while not self.eat('}'):
            key = self.name()
            if key in ('expected_mode', 'expected_mode_only'):
                self.take('(')
                self.program.angle = json.loads(self.take())
                self.take(')')
            else:
                self.take(':')
                kind = self.name()
                index, params, limits, init = None, [], None, None
                if self.eat('['):
                    index = self.expr()
                    self.take(']')
                if self.eat('('):
                    params = self.items(')', self.expr)
                if kind == 'counter':
                    limits = self.expr()
                if kind == 'group':
                    init = self.fields()
                elif self.eat('='):
                    init = self.expr()
                    if init[:2] == ('binary', 'in') and init[3][0] == 'list':
                        init = ('domain', init[2], init[3])
                if key in fields:
                    self.error('duplicate field')
                fields[key] = (kind, index, params, limits, init)
            self.lines()
        return fields

    def parse(self):
        self.lines()
        while self.eat('reference'):
            self.command()
            self.lines()
        self.take('program')
        self.program = p = Program(self.name())
        self.take('{')
        self.lines()
        while not self.eat('}'):
            if self.field_update():
                p.body.append(self.assignment_or_call())
            elif self.eat('const'):
                name = self.name()
                self.take('=')
                p.constants[name] = self.expr()
            elif self.eat('board'):
                name = self.name()
                self.take('(')
                p.boards[name] = self.items(')', self.expr)
            elif self.eat('state'):
                p.fields.update(self.fields())
            elif self.eat('precision'):
                p.precision = int(self.take())
            elif self.eat('fn'):
                name = self.name()
                if name in ('board', 'break', 'continue', 'else', 'expected_mode',
                            'expected_mode_only', 'fn', 'for', 'halt', 'if', 'loop', 'match',
                            'otherwise', 'pause', 'preview', 'program', 'read', 'return', 'state'):
                    self.error(f'reserved function name {name}')
                self.take('(')
                p.functions[name] = (self.items(')', self.name), self.block())
            else:
                p.body.append(self.statement())
            self.lines()
        self.lines()
        if self.token:
            self.error('trailing source')
        return p


def parse(source):
    return Parser(source).parse()
