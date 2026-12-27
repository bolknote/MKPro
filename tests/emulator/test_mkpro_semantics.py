"""Independent expected answers for the reference semantics and generator."""
from decimal import Decimal as D
import os
from pathlib import Path
import tempfile
import unittest

from mkpro_reference import Interpreter
from mkpro_reference.runtime import Stop
from mkpro_reference.decimal61 import Unsupported, binary, from_display, number
from mkpro_reference.fuzz import check, read_cases, trial, Worker
from mkpro_reference.generator import alternate_inputs, corpus, generate, shape
from mkpro_reference.syntax import SourceError, parse


REGRESSIONS = Path(__file__).parent / 'fixtures' / 'mkpro-semantics.json'


def run(body, *inputs, draws=(), fields='', **kwargs):
    source = f'program Probe {{\nstate {{\n{fields}\n}}\n{body}\n}}'
    return Interpreter(source, inputs, draws=draws, **kwargs).run()


class SemanticsTest(unittest.TestCase):
    def test_examples_are_source_parseable(self):
        files = sorted((Path(__file__).resolve().parents[2] / 'examples').glob('*.mkpro'))
        self.assertTrue(files)
        for file in files:
            with self.subTest(file=file.name):
                self.assertTrue(parse(file.read_text()).name)
        with self.assertRaises(SourceError):
            parse('program Error { halt(1 + ) }')

    def test_decimal_alignment_and_display(self):
        self.assertEqual(binary('-', D(10), D('9.9999995')), D('0.000001'))
        self.assertEqual(binary('-', D('9.9999995'), D(10)), D(0))
        self.assertEqual(binary('/', D(2), D(3)), D('0.66666666'))
        self.assertEqual(binary('%', D(-7), D(3)), D(-1))
        self.assertEqual(binary('%', D(7), D(-3)), D(1))
        self.assertEqual(binary('*', D('10.3125'), D('10.3125')), D('106.34765'))
        self.assertEqual(binary('*', D(9876542), D('1.25')), D(12345678))
        self.assertEqual(binary('*', D(9876542), D('-1.25')), D(-12345678))
        self.assertEqual(binary('%', D(10), D('9.9999995')), D('1E-6'))
        self.assertEqual(binary('%', D(12345678), D('1.25')), D(0))
        self.assertEqual(from_display('-9,1      -04'), D('-.00091'))
        self.assertEqual(from_display('7,5      13'), D('7.5e13'))
        with self.assertRaises(ArithmeticError):
            number('123456789')
        with self.assertRaises(ValueError):
            from_display('ЕГГОГ')

    def test_game_dialogues(self):
        examples = Path(__file__).resolve().parents[2] / 'examples'
        for name, inputs, outputs in [
                ('functions-demo', [-3, 4], [None, None, 25]),
                ('tic-tac-toe', [1, 2, 7], [5, 8, 9, 1000000]),
                ('tic-tac-toe', [2, 4, 9, 2], [5, 6, 1, 8, 0])]:
            with self.subTest(source=name, inputs=inputs):
                vm = Interpreter((examples / (name + '.mkpro')).read_text(), inputs).run()
                self.assertEqual([s.display for s in vm.stops], outputs)
                self.assertEqual([s.answer for s in vm.stops if s.answer is not None], inputs)
                self.assertEqual(vm.stops[-1].kind, 'halt')

    def test_precedence_and_false_branches(self):
        membership = Interpreter('''program Negations {
board f(0..3,0..0)
state { m: cells(f) = 0 }
m += 1
pause(!!2 in m)
halt(!(!2) in m)
}''').run()
        self.assertEqual([s.display for s in membership.stops], [0, 1])
        vm = run('''x = 0 && read()
x += 1 || random()
pause(-2^2)
pause(2**3**2)
halt(x + (read() == 5))''', 5, fields='x: packed')
        self.assertEqual([s.display for s in vm.stops], [-4, 512, 2])
        self.assertEqual(vm.trace, [('input', D(5))])

    def test_effects_and_scopes(self):
        vm = run('''fn bump(x) {
 n++
 return x + n
}
if read() && bump(x) { x = bump(read()) }
halt(x, n:02)''', 1, 4, fields='x: packed = 2\nn: packed = 0')
        self.assertEqual([s.kind for s in vm.stops], ['read', 'read', 'halt'])
        self.assertEqual(vm.stops[-1].display, 602)
        self.assertEqual(vm.state['x'], 6)

    def test_keyboard_and_mutable_storage(self):
        vm = run('''if 1 { pause(1) } else { pause(2) }
a[read()] += read()
pause(a[1])
halt(a[2])''', 2, 5, fields='a: packed[1..2] = [3,4]')
        self.assertEqual([(s.display, s.answer) for s in vm.stops],
                         [(1, 2), (None, 5), (3, None), (9, None)])
        with self.assertRaisesRegex(ValueError, 'missing keyboard'):
            run('halt(read() - read())', 1)
        self.assertEqual(run('halt(read() - read())', 3, 2).stops[-1].display, 1)

    def test_loop_edges_and_short_circuit(self):
        vm = run('''for i in 5..0 step -1 {
 if i == 4 { continue }
 if i < 2 { break }
 unless i == 3 { x += i }
}
halt(x + 10 * i)''', fields='i: counter 0..5\nx: packed = 0')
        self.assertEqual(vm.stops[-1].display, 17)
        with self.assertRaises(TimeoutError):
            run('loop { continue }', steps=8)

    def test_draw_stream_and_board(self):
        vm = Interpreter('''program Game {
 board field(1..4, 0..0)
 state {
   keys: cells(field) = 0
 }
 keys += random(1..4)
 keys += 4
 pause(2 in keys)
 halt(neighbor_count(keys, 3))
}''', draws=['0.4']).run()
        self.assertEqual([s.display for s in vm.stops], [1, 2])
        self.assertEqual(vm.draw_count, 1)
        self.assertEqual(run('halt(random(3..3))', draws=[0]).draw_count, 1)
        with self.assertRaises(Unsupported):
            run('halt(random())')

    def test_raw_and_masks(self):
        vm = run('''raw {
 takes Y = 4, X = 7
 returns X -> result
 clobbers X, Y, X1
 code {
   -
 }
}
preview(result)
halt(cell_has(cell_set(8, 3, 2), 3, 2))''', fields='result: packed')
        self.assertEqual(vm.previews, [-3])
        self.assertEqual(vm.stops[-1].display, 1)

    def test_display_preserves_leading_zeroes(self):
        vm = run('pause(9:02, 5:02)\nhalt(1, next(42))\nfn next(t) { return t + 1 }')
        self.assertEqual(vm.stops[0].display, '0905')
        result = {'size': 20, 'setup': 0, 'screens': ['0905,', '143,']}
        self.assertIn('metadata', check(vm.stops, result))
        result.update(kinds=['P', 'H'], draws=[0, 0])
        self.assertIsNone(check(vm.stops, result))
        result['screens'][0] = '905,'
        self.assertIn('stop 1', check(vm.stops, result))

    def test_composed_displays(self):
        vm = run('''pause(a, b:02)
pause(a:02, b:02)
pause(a, b:2)
pause(a, ".", b:02)
pause(1, sum(b, b))
pause(1, sqr(b))
a = 0
pause(a, b:2)
halt(a, ".", b)''', fields='a: counter 0..23 = 9\nb: counter 0..99 = 5')
        self.assertEqual([s.display for s in vm.stops],
                         [905, '0905', '9 5', '9,05', 1010, 10025, 5, D('.05')])
        result = {'size': 30, 'setup': 0, 'kinds': ['P'] * 7 + ['H'], 'draws': [0] * 8,
                  'screens': ['905,', '0905,', '9 5,', '9,05', '1010,', '10025,', '5,', '5,  -02']}
        self.assertIsNone(check(vm.stops, result))

    def test_replay_and_structure(self):
        cases = list(corpus(26122762, 250))
        self.assertEqual(len({shape(c.source) for c in cases}), len(cases))
        keys = {shape(c.source) for c in cases}
        self.assertFalse(any(shape(c.source) in keys for c in corpus(26122762, 20, keys)))
        inputs = [D(x) for c in cases for x in c.inputs]
        self.assertIn(0, inputs)
        self.assertTrue(any(x < 0 for x in inputs))
        self.assertTrue(any(x != int(x) for x in inputs))
        self.assertEqual(shape('r -= 15.8 * 2'), shape('r -= 3 * 5'))
        for case in cases:
            self.assertEqual(generate(26122762, case.index), case)
            self.assertEqual(case.execute().stops[-1].kind, 'halt')
            alt = alternate_inputs(case)
            if alt:
                self.assertEqual(case.source, alt.source)
                self.assertNotEqual(case.inputs, alt.inputs)
                vm = alt.execute()
                self.assertEqual(vm.draw_count, len(alt.draws))
                self.assertIsNone(next(vm.inputs, None))
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'cases.jsonl'
            path.write_text('{"index":1,"source":"program P { halt(3) }","inputs":[],'
                            '"draws":[],"features":[],"expected":[999]}\n')
            self.assertEqual(read_cases(path)[0].execute().stops[-1].display, 3)

    def test_exponents_and_masks(self):
        for expression in ('x ^ y', 'x ** y', 'pow(x, y)'):
            with self.subTest(expression=expression), self.assertRaisesRegex(Unsupported, 'exponent'):
                run(f'x = read()\ny = read()\nhalt({expression})', 3, 2, fields='x: packed\ny: packed')
        self.assertEqual(run('halt(3 ^ 2)').stops[-1].display, 9)
        self.assertEqual(run('fn power() { return a[1] }\nhalt((-2) ^ power())',
                             fields='a: packed[1..2] = [3, 2]').stops[-1].display, -8)
        with self.assertRaises(Unsupported):
            run('a[1] = read()\nhalt(3 ^ a[1])', 2, fields='a: packed[1..2] = [3, 2]')
        self.assertEqual(run('halt(bit_set(8.2, 3) != bit_set(8.2, 3))').stops[-1].display, 0)
        with self.assertRaises(Unsupported):
            run('halt(bit_set(8.2, 3) < 9)')

    def test_interaction_coverage(self):
        tags = {tag for case in corpus(26123053, 500) for tag in case.features}
        self.assertFalse({'return-edge', 'unary-proof', 'exponent-entry', 'ordered-takes',
                          'joined-prompt', 'input-value', 'first-label', 'literal-screen',
                          'fraction-screen', 'mask-equality', 'loop-input', 'roll-sequence'} - tags)

    def test_pinned_oracle_answers(self):
        # Keep the actual programs stable across changes to the generator.
        # These expectations are independent of the ROM and both compiler modes.
        expected = {
            0: [7, 10],                   # reduced indexed update
            1: ['1 5'],                   # display prefix clobbers unstored keyboard input
            2: [1],                       # y + 1, then subtract y
            3: [2], 4: [1], 5: [1],       # add, count neighbours, remove absent cell
            6: [8], 7: [1], 8: [-96],     # nested cell macros preserve pending operands
            9: [6], 10: [3],              # diagonal indices
            11: [1], 12: [0],             # signed zero on either side of max
            13: [D('1E-6'), D('1E-6')],
            14: [0, 0],                   # folded and runtime remainder
            15: [2, 2],                   # literal and dynamic match labels
            16: [1],                      # fixed digit across a spatial count
            17: [1], 18: [0],             # !x in m and (!x) in m
            19: [3, 1], 20: [0, 0],       # conditional input
            21: [20],                     # seeded random interval
            22: [10],                     # three consecutive raw additions
            23: [104, 104, 1074],         # inferred field widths
            24: [4], 25: [4],             # uppercase builtin and # comment
            26: ['8,С'],                  # hexadecimal nibble on the display
            27: [0],                      # signed zero carried across an assignment
            28: [0, 2], 29: [0],          # preserve calls and keyboard inputs inside min
            30: [2, 1],                   # evaluate a computed label once
            595: [D('.99999999'), 1],     # full mantissa entered via ВП
            1599: [3],                    # jump bypassing a recall at a shared test
            6308: [0, -1],                # repeated pure predicate fits the budget
            9646: [0, 104, 1],           # shared operand inside a compound assignment
            18148: [D('-102.59765')],     # unshifted multiplication
            408: [3, 3],                  # nested min/max after a pause
            599: [7, 7],                  # original indirect minimum
            222: [1, 3, 0],               # clear before keyboard entry
            243: [D('14.5')],             # raw input after a carried read
            630: [4, D('4.25'), D('.25')],
            1539: [16, 18],               # update with a repeated operand
            2059: [D('.5'), 0],           # bit helper uses all stack slots
            3136: [5, D('1.25')],         # false edge and a delayed definition
            3573: [0, D('-.25')],
            3690: [12, 402, 10],          # inverted comparison mask
            4573: [D('-.75'), -3, 504, -4],  # a deferred update needs another stack level
            6057: [2],                    # signed literal after stack lift
            9736: [20],                   # shared pending input
            10422: [D('3.5'), 203, D('5.5')],
            15375: [2],                   # fractional part of a negative integer
            16633: [0, 0],                # branchless mask over a keyboard value
            31: [2],
            32: [1],
            33: [D('2.5')],
            34: [-2],
            7173: [-1],
            36: [D('-1E-8')],
            37: [0],
            38: [1],
            39: [1],
            40: [-1],
            41: [1],
            42: [1, 3],
            43: [1, 3],
            44: [42, 3],
            45: [42, 3],
            46: ['1 2'],
            47: ['L02,02'],
            48: [7],
            49: [7],
            50: ['ЕГГ0Г', 1],
            51: ['ЕГГ0Г'],
            52: ['1С2'],
            53: ['1,2'],
            54: [9],
            55: [42, 7],
            56: [42, 7],
            57: [99999998, 0],
            58: [99999999, 0],
            59: [1],
            60: [2, 6, 1],
        }
        cases = read_cases(REGRESSIONS)
        self.assertCountEqual([c.index for c in cases], expected.keys())
        for case in cases:
            with self.subTest(index=case.index):
                visible = [s.display for s in case.execute().stops if s.display is not None]
                self.assertEqual(visible, expected[case.index])


@unittest.skipUnless(os.environ.get('MKPRO_SEMANTIC_RUNNER'), 'needs the native ROM runner')
class ROMTest(unittest.TestCase):
    def test_equal_displays_do_not_mask_different_effects(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for original, mutation, reason in [
                ('halt(7)', 'pause(7)\nhalt(99)', 'wanted halt'),
                ('halt(random(3..3))', 'halt(3)', 'wanted 1 draws')]:
            events = run(original, draws=['0.4']).stops
            for mode in (False, True):
                result = worker.run('program P {\n' + mutation + '\n}', events, mode)
                self.assertIn(reason, check(events, result) or '')

    def test_keyboard_power_uses_the_rom_instruction(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        events = [Stop('read', None, D(3)), Stop('read', None, D(2)), Stop('halt', D('8.9999984'))]
        for expression in ('x ^ y', 'x ** y', 'pow(x, y)'):
            source = ('program Power {\nstate {\nx: packed\ny: packed\n}\n'
                      'x = read()\ny = read()\nhalt(' + expression + ')\n}')
            for mode in (False, True):
                with self.subTest(expression=expression, no_search=mode):
                    result = worker.run(source, events, mode)
                    self.assertIsNone(check(events, result), str(result))

    def test_roll_stream_after_copy_or_call(self):
        # The draw count alone cannot detect an RNG stuck on the first roll.
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        rolls = [4, 6, 9, 1, 8, 9, 4, 6]
        for field, init in [('a: packed', 'a = random(1..9)\nn = a'),
                            ('a: packed[1..2]', 'a[2] = random(1..9)\nn = a[2]'),
                            ('', 'n = roll()')]:
            for expression, expected in [('int(n)', rolls), ('abs(-n)', rolls),
                                         ('n % 2', [v % 2 for v in rolls]),
                                         ('int(n / 2)', [v // 2 for v in rolls])]:
                source = (f'program Rolls {{\nstate {{\nn: packed\n{field}\n}}\n'
                          'fn roll() { return random(1..9) }\n'
                          f'loop {{\n{init}\npause({expression})\n}}\n}}')
                events = [Stop('pause', D(n), draws=i + 1) for i, n in enumerate(expected)]
                for mode in (False, True):
                    with self.subTest(init=init, expression=expression, no_search=mode):
                        result = worker.run(source, events, mode)
                        self.assertIsNone(check(events, result), str(result))

    def test_static_diagnostics(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for body, message in [
                ('fn unused() { return 0 && typo }\nhalt(1)', 'typo'),
                ('fn unused() { return 1 || typo }\nhalt(1)', 'typo'),
                ('halt(bit_mask(-1))', '0..27'),
                ('halt(bit_mask(1.5))', '0..27'),
                ('halt(bit_set(8, 28))', '0..27'),
                ('a[sin(0)] = 8\nhalt(i)', '1..2'),
                ('a[cos(0) / 2] = 8\nhalt(i)', '1..2'),
                ('a[1 - random(1..1)] = 8\nhalt(i)', '1..2'),
                ('for i in 99999999..99999999 { pause(i) }\nhalt(0)', 'cannot advance'),
                ('for i in -99999999..-99999999 step -1 { pause(i) }\nhalt(0)', 'cannot advance')]:
            source = ('program Check {\nstate {\ni: packed = 6\n'
                      'a: packed[1..2] = [1, 2]\n}\n' + body + '\n}')
            for mode in (False, True):
                with self.subTest(body=body, no_search=mode):
                    result = worker.run(source, [Stop('halt', None)], mode)
                    self.assertIn(message, result.get('error', ''))

    def test_pinned_counterexamples(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for case in read_cases(REGRESSIONS):
            with self.subTest(index=case.index):
                row = trial(worker, case)
                self.assertEqual(row['errors'], [], case.source + str(row['errors']))


if __name__ == '__main__':
    unittest.main()
