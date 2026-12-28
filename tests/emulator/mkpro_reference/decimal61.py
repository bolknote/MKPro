"""Reference arithmetic using decimal digits, never binary floating point."""
from decimal import Decimal as D, ROUND_DOWN, ROUND_HALF_DOWN, ROUND_HALF_UP, localcontext
import operator
import re


class Unsupported(ValueError):
    """Hardware behaviour without an independent model. Never count as a pass."""


def round_word(x, mode=ROUND_HALF_UP):
    if not x:
        return D(0)
    if x.adjusted() > 99:
        raise ArithmeticError('MK-61 overflow')
    # The display blanks tiny orders, but the ALU retains the word. Even
    # (1E-99)^2 * 1E99 recovers 1E-99 on the ROM. Do not extrapolate past
    # the product of two smallest representable inputs.
    if x.adjusted() < -198:
        raise Unsupported('order below the verified internal MK-61 range')
    word = x.quantize(D(1).scaleb(x.adjusted() - 7), rounding=mode).normalize()
    if word.adjusted() > 99:
        raise ArithmeticError('MK-61 overflow')
    return word


def shift(x, places):
    # Decimal alignment happens before the operation. Round *each* digit
    # shifted out, including signed ties, towards +infinity at the midpoint.
    for i in range(x.as_tuple().exponent + 1, places + 1):
        x = x.quantize(D(1).scaleb(i), rounding=ROUND_HALF_DOWN if x < 0 else ROUND_HALF_UP)
        if not x:
            break
    return x


def add(x, y):
    if not x or not y:
        return round_word(x or y)
    places = max(x.adjusted(), y.adjusted()) - 7
    return round_word(shift(x, places) + shift(y, places))


def number(token):
    x = D(token)
    if not x.is_finite() or (x and abs(x.adjusted()) > 99):
        raise ArithmeticError(f'invalid MK-61 word {token}')
    if x != round_word(x):
        raise ArithmeticError(f'literal exceeds eight digits {token}')
    return x.normalize()


def from_display(text):
    m = re.fullmatch(r'(-?\d+,\d*)(?:\s*(-\d\d)|\s+(\d\d))?', text)
    if not m:
        raise ValueError(f'not a decimal display {text!r}')
    return D(m[1].replace(',', '.')).scaleb(int(m[2] or m[3] or 0))


def fraction(x):
    return x - int(x)


def binary(op, a, b):
    if isinstance(a, tuple) or isinstance(b, tuple):
        # Hex mantissas cannot be subtracted as Decimal values. Only
        # exact pattern equality is defined for these non-BCD operands.
        if op in ('==', '!='):
            return D(int((a == b) == (op == '==')))
        raise Unsupported(f'{op} with a hexadecimal mask')
    if op in ('==', '!=', '>', '<', '<=', '>='):
        diff = add(a, -b)
        compare = {'==': operator.eq, '!=': operator.ne, '>': operator.gt, '<': operator.lt,
                   '<=': operator.le, '>=': operator.ge}
        return D(int(compare[op](diff, 0)))
    if op == '+':
        return add(a, b)
    if op == '-':
        return add(a, -b)
    if op == '*':
        # IK1306 rounds the last digit on a right normalization shift.
        # With no shift the eighth place is simply truncated.
        product = a * b
        shifted = product.adjusted() > a.adjusted() + b.adjusted()
        return round_word(product, ROUND_HALF_UP if shifted else ROUND_DOWN)
    if op == '/':
        return round_word(a / b, ROUND_DOWN)
    if op == '%':
        if not b:
            raise ZeroDivisionError('remainder by zero')
        return add(a, -binary('*', D(int(binary('/', a, b))), b))
    if op in ('^', '**'):
        odd = abs(int(b))
        while odd and odd % 2 == 0:
            odd //= 2
        if abs(b) <= 99 and b == int(b) and odd <= 9:
            if b < 0:
                return binary('/', D(1), binary('^', a, -b))
            if b == 0:
                return D(1)
            half = binary('^', a, D(int(b) // 2))
            power = binary('*', half, half)
            return binary('*', power, a) if int(b) % 2 else power
        if a == 10 and b == int(b) and abs(b) <= 99:
            return D(1).scaleb(int(b))
        raise Unsupported('general F x^y requires a hardware oracle')
    raise Unsupported(op)


def nibbles(value):
    if isinstance(value, tuple):
        return value
    mantissa = abs(value).scaleb(7 - value.adjusted()) if value else D(0)
    return tuple(map(int, f'{int(mantissa):08d}'[1:]))


def bitwise(op, a, b=None):
    operation = {'bit_and': operator.and_, 'bit_or': operator.or_,
                 'bit_xor': operator.xor, 'bit_not': operator.xor}[op]
    other = (15,) * 7 if b is None else nibbles(b)
    result = tuple(operation(x, y) for x, y in zip(nibbles(a), other))
    if max(result) > 9:
        return result  # Preserve A..F in a chain of logical operations.
    return D('8.' + ''.join(map(str, result)))


def mask_display(digits):
    # BCD values A..F occupy ordinary mantissa positions on this display.
    symbols = '0123456789-LСГЕ '
    return '8,' + ''.join(symbols[d] for d in digits).rstrip('0').rstrip()


def mask(index):
    if not 0 <= index < 28 or index != int(index):
        raise ValueError('bit index outside 0..27')
    pos, offset = divmod(int(index), 4)
    return D(8) + D(1 << offset).scaleb(-1 - pos)


def builtin(name, args):
    a = args[0] if args else None
    if a == 1 and name == 'acos':
        return D(0)
    if a == 0 and name in ('sin', 'cos', 'tan'):
        return D(int(name == 'cos'))  # independent of the angle mode
    if name == 'abs':
        return abs(a)
    if name == 'sign':
        return D((a > 0) - (a < 0))
    if name == 'int':
        return D(int(a))
    if name == 'frac':
        return fraction(a)
    if name == 'sum':
        for b in args[1:]:
            a = add(a, b)
        return a
    if name == 'sqr':
        return binary('*', a, a)
    if name == 'inv':
        return binary('/', D(1), a)
    if name in ('min', 'max', 'min0', 'max0'):
        if name.endswith('0') and D(0) in args:
            return D(0)
        return (min if name.startswith('min') else max)(args)
    if name == 'pow':
        return binary('^', *args)
    if name == 'pow10':
        return binary('^', D(10), a)
    if name in ('grid_norm', 'grid_wrap'):
        if abs(int(a)) > 99999999:
            raise Unsupported('grid coordinate exceeds the exact eight-digit range')
        width = int(args[1]) if len(args) > 1 else 4
        return D((int(a) - 1) % width + 1)
    if name in ('diag_left_index', 'diag_right_index'):
        index = a + args[1] if name == 'diag_left_index' else a - args[1]
        return D((int(index) - 1) % 4 + 1)
    if name == 'eq_any':
        product = D(1)
        for label in args[1:]:
            product = binary('*', product, add(a, -label))
        return product
    if name == 'near_any':
        return add(args[1], -min(abs(add(a, -b)) for b in args[2:]))
    if name in ('digit_at', 'digit_set', 'digit_add'):
        if args[1] != int(args[1]):
            raise Unsupported('digit position must be an integer')
        unit = D(10) ** (int(args[1]) - 1)
        digit = D(int(a / unit)) % 10
        if name == 'digit_at':
            return digit
        # Clearing the old digit and adding the new one are two separately
        # aligned operations. Computing a combined delta changes rounding.
        if name == 'digit_set':
            a = add(a, -binary('*', unit, digit))
        return add(a, binary('*', unit, args[2]))
    if name in ('packed_digit', 'packed_add', 'packed_score'):
        unit = D(10) ** int(args[1])
        if name == 'packed_add':
            return add(a, binary('*', unit, args[2]))
        value = fraction(binary('/', a, unit))
        if name == 'packed_digit':
            return value
        diff = add(value, -args[2])
        return binary('*', diff, diff)
    if name == 'bit_mask':
        return mask(a)
    if name in ('cell_used', 'cell_mark'):
        name = 'cell_has' if name == 'cell_used' else 'cell_set'
    if name in ('cell_mask', 'cell_has', 'cell_clear', 'cell_toggle', 'cell_set'):
        # A leading one fixes the column. Each row has its own bit in
        # that column's mantissa digit on the four-by-four board.
        x, y = args[-2:]
        if x not in range(1, 5) or y not in range(1, 5):
            raise Unsupported('cell coordinate outside 1..4')
        if name == 'cell_mask':
            return D(10 ** int(x) + (1 << (int(y) - 1)))
        return builtin('bit_' + name[5:], [a, (x - 1) * 4 + y - 1])
    if name in ('bit_and', 'bit_not', 'bit_or', 'bit_xor'):
        return bitwise(name, *args)
    if name in ('bit_has', 'bit_clear', 'bit_toggle', 'bit_set'):
        m = mask(args[1])
        if name == 'bit_has':
            return D(int(bitwise('bit_and', a, m) != 8))
        if name == 'bit_clear':
            return bitwise('bit_and', a, bitwise('bit_not', m))
        return bitwise('bit_xor' if name == 'bit_toggle' else 'bit_or', a, m)
    if name == 'pi':
        return D('3.1415926')
    if name == 'e':
        return D('2.7182818')
    if name == 'sqrt':
        return round_word(a.sqrt(), ROUND_DOWN)
    if name in ('lg', 'ln', 'exp'):
        with localcontext() as ctx:
            ctx.prec = 40
            return round_word({'lg': a.log10, 'ln': a.ln, 'exp': a.exp}[name](), ROUND_DOWN)
    raise Unsupported(f'no reference semantics for {name}()')
