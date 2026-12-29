"""Independent expected answers for the reference semantics and generator."""
from dataclasses import asdict, replace
from itertools import product
from decimal import Decimal as D
import json
import os
import re
from pathlib import Path
import tempfile
import unittest

from mkpro_reference import Interpreter
from mkpro_reference.runtime import Stop
from mkpro_reference.decimal61 import Unsupported, binary, from_display, number
from mkpro_reference.fuzz import (Worker, check, coverage_pairs, minimize, phase_cases, read_cases,
                                  saved_case, trial)
from mkpro_reference.generator import (Case, COLD_ROLLS, REQUIRED_RELATIONS, alternate_inputs,
                                        corpus, generate, pair_key, required_pairs, shape)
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
            stops = case.execute().stops
            self.assertEqual(stops[-1].kind, 'pause' if case.stop_limit else 'halt')
            if case.stop_limit:
                self.assertEqual(len(stops), case.stop_limit)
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

    def test_stream_length_is_part_of_the_case(self):
        case = Case(0, 'program Stream { loop { pause(1) } }', [], [], [], stop_limit=5)
        row = trial(None, case, modes=())
        self.assertEqual(row['errors'], [])
        self.assertEqual(len(row['expected']), 5)
        self.assertEqual(saved_case(row), case)
        early = 'program Early {\npause(1)\nhalt(1)\n}'
        for limit in (2, 5):
            short = Case(0, early, [], [], [], stop_limit=limit)
            self.assertIn('reference: incomplete pause stream', trial(None, short, modes=())['errors'])
        self.assertIn('reference: missing final halt',
                      trial(None, Case(0, 'program P { pause(1) }', [], [], []), modes=())['errors'])

    def test_exponents_and_masks(self):
        for expression in ('x ^ y', 'x ** y', 'pow(x, y)'):
            with self.subTest(expression=expression), self.assertRaisesRegex(Unsupported, 'exponent'):
                run(f'x = read()\ny = read()\nhalt({expression})', 3, 2, fields='x: packed\ny: packed')
        self.assertEqual(run('halt(3 ^ 2)').stops[-1].display, 9)
        self.assertEqual(run('fn power() { return a[1] }\nhalt((-2) ^ power())',
                             fields='a: packed[1..2] = [3, 2]').stops[-1].display, -8)
        bank = 'a: packed[1..2] = [3, 2]\ni: counter 1..2 = 1'
        self.assertEqual(run('a[2] = 1\nhalt(read() ^ a[i])', -2,
                             fields=bank).stops[-1].display, -8)
        with self.assertRaises(Unsupported):
            run('i = read()\na[i] = 1\nhalt(read() ^ a[1])', 2, -2, fields=bank)
        effects = run('fn cube(t) { return 3 }\nhalt(read() ^ cube(read()))', -2, 1)
        self.assertEqual([s.display for s in effects.stops], [None, None, -8])
        with self.assertRaises(Unsupported):
            run('fn id(t) { return t }\nhalt((-2) ^ id(read()))', 3)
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

    def test_function_prompt_boundaries(self):
        for end, kinds in [('t', ['pause', 'read', 'halt']),
                           ('read()', ['pause', 'halt'])]:
            expr = 'showval(3) + read()' if end == 't' else 'showval(3) + 3'
            stops = run(f'fn showval(t) {{\npause(t)\nreturn {end}\n}}\nhalt({expr})', 5).stops
            self.assertEqual([stop.kind for stop in stops], kinds)
            self.assertEqual(stops[-1].display, 8)

    def test_internal_word_and_display_are_distinct(self):
        for power in (50, 70, 99):
            tiny = D(1).scaleb(-power)
            self.assertEqual(binary('*', tiny, tiny), tiny * tiny)
            trace = run('x = read()\npause(sqr(x))\nhalt((x * x) / x)',
                        tiny, fields='x: packed').stops
            self.assertEqual([s.display for s in trace], [None, 0, tiny])
        trace = run('x = read()\nx = sqr(x)\npause(x)\nhalt(x * 1E50)',
                    '1E-50', fields='x: packed').stops
        self.assertEqual([s.display for s in trace], [None, 0, 0])
        self.assertEqual(run('halt(" 1 ")').stops[-1].display, '1')
        self.assertEqual(run('halt(digit_set(-99999999, 8, 2))').stops[-1].display, 10000001)
        with self.assertRaisesRegex(SourceError, 'reserved'):
            run('fn read() { return 7 }\nhalt(read())')

    def test_metamorphic_corpus_and_replay(self):
        cases = [c for c in corpus(26123123, 1000) if c.variants]
        names = {name for case in cases for name in case.variants}
        self.assertFalse({'mask-carry', 'mask-match', 'power-entry', 'square-input',
                          'argument-input', 'reused-input', 'partial-prompt', 'text-alias',
                          'renamed-formal', 'bank-roll', 'bank-absolute', 'even-roll', 'half-roll',
                          'tiny-square', 'digit-position'} - names)
        for case in cases:
            row = trial(None, case, modes=())
            self.assertFalse(row['errors'], row)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'cases.jsonl'
            path.write_text(json.dumps(asdict(cases[0])) + '\n')
            self.assertEqual(read_cases(path), cases[:1])
        # Each program is valid in isolation. The relation is deliberately
        # false despite identical numeric results at the last stop.
        case = Case(0, 'program P { halt(1) }', [], [], [],
                    {'lost-stop': 'program P {\npause(1)\nhalt(1)\n}'})
        self.assertIn('lost-stop: source traces differ', trial(None, case, modes=())['errors'])

    def test_required_coverage_and_alternate_inputs(self):
        from collections import Counter
        cases = list(required_pairs(26123207, 3))
        self.assertEqual(Counter(name for c in cases for name in c.variants),
                         Counter({k: 3 for k in REQUIRED_RELATIONS}))
        for case in cases:
            self.assertFalse(trial(None, case, modes=())['errors'])
            if case.inputs:
                alt = alternate_inputs(case)
                self.assertNotEqual(case.inputs, alt.inputs)
                self.assertEqual(alt.variants, case.variants)
                self.assertFalse(trial(None, alt, modes=())['errors'])

    def test_distinct_pairs_and_coverage(self):
        cases = list(required_pairs(26123401, 8))
        keys = {(name, pair_key(case, variant)) for case in cases
                for name, variant in case.variants.items()}
        self.assertEqual(len(keys), 8 * len(REQUIRED_RELATIONS))
        coverage = coverage_pairs([{'index': 7, 'normal': {'coverage': ['a']},
                                    'relations': {'swap': {'noSearch': {'coverage': ['b', 'c']}}}}])
        self.assertEqual(coverage, {'b + c': dict(index=7, variant='swap', mode='noSearch')})

    def test_reduction_preserves_the_reason_and_trace(self):
        class Fault:
            def run(self, source, events, no_search):
                return dict(size=2, setup=0, screens=['0,'] * len(events), kinds=['H'] * len(events),
                            draws=[0] * len(events))

        case = Case(1, 'program P {\nstate { x: packed }\nx = 3\nhalt(2)\n}', [], [], [])
        result = trial(Fault(), case)
        reduced = minimize(Fault(), case, result)
        self.assertNotIn('x = 3', reduced['source'])
        self.assertEqual(reduced['errors'], result['errors'])
        self.assertEqual(reduced['expected'], result['expected'])

    def test_range_spelling_owns_the_draw(self):
        vm = run('fn random(t) { return 7 }\npause(random(3))\nhalt(random(3..3))',
                 draws=['0.4'])
        self.assertEqual([(s.display, s.draws) for s in vm.stops], [(7, 0), (3, 1)])

    def test_exclusions_cannot_hide_mandatory_checks(self):
        from types import SimpleNamespace
        args = SimpleNamespace(seed=42, count=12, quota=1, exclude=[])
        mandatory = [phase_cases(args, name) for name in ('regressions', 'metamorphic')]
        seen = phase_cases(args, 'fresh') + mandatory[0] + mandatory[1]
        with tempfile.TemporaryDirectory() as directory:
            saved = Path(directory) / 'cases.jsonl'
            saved.write_text(''.join(json.dumps(asdict(c)) + '\n' for c in seen))
            args.exclude = [saved]
            for name, expected in zip(('regressions', 'metamorphic'), mandatory):
                self.assertEqual(phase_cases(args, name), expected)
            fresh = {shape(c.source) for c in phase_cases(args, 'fresh')}
            self.assertEqual(len(fresh), args.count)
            self.assertTrue(fresh.isdisjoint(shape(c.source) for c in seen))

    def test_diagnostics_require_both_modes(self):
        class BrokenRunner:
            def run(self, source, events, fast):
                return {'error': 'worker exited' if fast else 'parse-error duplicate'}

        case = Case(0, 'program P {}', [], [], [], diagnostic='duplicate')
        self.assertEqual(trial(BrokenRunner(), case)['errors'],
                         ["noSearch: expected diagnostic 'duplicate'"])

    def test_unsupported_numeric_domains(self):
        for expression in ['grid_norm(1E8, 9)', 'grid_wrap(-1E8, 7)',
                           'digit_add(0, 1.5, 1)', 'digit_at(1, 0.9)', 'digit_set(1, 1.5, 2)']:
            with self.subTest(expression=expression), self.assertRaises(Unsupported):
                run(f'halt({expression})')
        self.assertEqual(run('halt(grid_norm(99999998, 9))').stops[-1].display, 8)

    def test_bad_variant_in_one_rom_mode_fails_the_pair(self):
        class MutatedRunner:
            def run(self, source, events, fast):
                broken = 'x * x' in source and fast
                return dict(size=1, setup=0, screens=['5,' if broken else '4,'],
                            kinds=['H'], draws=[0])

        source = 'program P {\nstate { x: packed = 2 }\nhalt(x ^ 2)\n}'
        case = Case(0, source, [], [], [], {'square': source.replace('x ^ 2', 'x * x')})
        row = trial(MutatedRunner(), case)
        self.assertIn('square: noSearch: ROM traces differ', row['errors'])
        self.assertEqual(row['relations']['square']['normal']['screens'], ['4,'])

    def test_small_board_and_score_domains(self):
        cases = {c.index: c for c in read_cases(REGRESSIONS)}
        for a, b, q in product((0, 1, 10, 11), repeat=3):
            marks = {a, b}
            # Every pair on this board shares a line and is adjacent.
            for index, value in [(350019, len(marks) if q in marks else 1),
                                 (350021, len(marks - {q})),
                                 (360018, 1 + (len(marks) if q in marks else 1))]:
                case = replace(cases[index], inputs=[a, b, q])
                with self.subTest(index=index, cells=case.inputs):
                    self.assertEqual([s.display for s in case.execute().stops],
                                     [None, None, None, value])
        for x, y in product(range(1, 6), repeat=2):
            case = replace(cases[350020], inputs=[x, y])
            with self.subTest(score=case.inputs):
                self.assertEqual([s.display for s in case.execute().stops],
                                 [None, None, min(x, 2 * y)])

            flag = int(x < y)
            r = 2 + int(x > y)
            r -= min(r, x) if y in (1, 3) else 1
            for index, expected in [
                    (360019, [D('2.25'), max(x, D('2.25'))]),
                    (360020, [min(x, D('3.5')), int(y == 1)]),
                    (360021, [flag, int(flag == ((y - 1) % 4 + 1) // 2)]),
                    (360022, [0 if x == max(y, 3) else max(y, 3) + y]),
                    (360023, [0 if x == y else x + y]),
                    (360046, [6 if x == 1 else 7]),
                    (360047, [r + (D(x) / 4 if x % 2 else 0)]),
                    (370068, [y - (x == 3) - D(x % 4) / 4]),
                    (370069, [x * 3, 0, 0]),
                    (370072, [D('0.25') + int(x == y == 3)])]:
                case = replace(cases[index], inputs=[x, y])
                with self.subTest(index=index, keys=case.inputs):
                    self.assertEqual([s.display for s in case.execute().stops],
                                     [None, None, *expected])

            for i, initial in [(1, 3), (2, 5)]:
                case = replace(cases[370071], inputs=[x, y, i])
                with self.subTest(slot=i, keys=case.inputs):
                    self.assertEqual([s.display for s in case.execute().stops],
                                     [None, None, None, initial + 5 * x, 2])

    def test_pinned_oracle_answers(self):
        # Keep the actual programs stable across changes to the generator.
        # Check the arithmetic independently of the compiler and interpreter.
        rolls = [4, 6, 9, 1, 8, 9, 4, 6, 4, 1, 6, 7]
        series = list(map(int, COLD_ROLLS))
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
            61: [0], 62: [7, 6, 0],
            63: [D('1E-99')], 64: [D('-0.1')], 65: [D('1E-50')],
            66: [7, 3], 67: [7, 3], 68: [7, 6], 69: [8, 3],
            70: [0], 71: [0], 72: [0], 73: [0], 74: [0],
            75: ['1 2,3'], 76: [D('.5')], 77: ['0,5'], 78: [8],
            86: [4, 6, 9], 87: [4, 6, 9], 88: [0, 0, 1], 89: [4, 6, 9],
            90: [7, 3], 91: [0], 92: [4, 6, 9],
            300000: [4], 300001: [6, 10, 5], 300002: [6, 10, 5],
            300003: [15, 10, 5], 300004: [15, 10, 5],
            300008: [3], 300011: [3], 300013: [1], 300014: [0, 0],
            300015: [1], 300016: [1], 300027: [0],
            **{i: [7, 3] for i in range(300028, 300032)},
            300032: [7, 5], 300033: [7, 5], 300034: [0], 300035: [7, 0],
            300036: [0], 300037: [0], 300038: [1], 300039: [0],
            300040: [3, 0], 300041: [3, 0],
            **{i: [0] for i in range(300042, 300049)},
            **{i: [D('1.2')] for i in range(300049, 300053)},
            300053: [D('1.1')], 300054: ['1,2'], 300055: ['L,1'],
            300056: ['L,0'], 300057: ['L,0'], 300058: ['L,0'],
            **{i: [4, 6, 9] for i in range(300059, 300064)},
            **{i: [0, 0, 1] for i in range(300064, 300067)},
            300067: [D('1E-50')], 300068: [-1], 300069: [1], 300070: [-1],
            300071: [1], 300072: [D('1E-50')], 300073: [D('1E-50')],
            **{i: [1] for i in range(300074, 300081)},
            300081: [11, 1], 300082: [3], 300083: [3], 300084: [3],
            **{i: [0] for i in range(300085, 300092)},
            310000: [7, 4], 310001: [-8], 310002: [-8], 310003: [D('-0.125')],
            310004: [16], 310005: [-8], 310006: [118], 310007: [111],
            310008: [D('1.02')], 310009: [D('1.02')], 310010: [12],
            **{i: [0] for i in range(310011, 310022)},
            310022: [-1], 310023: [1], 310024: [1], 310025: [D('1E-50')],
            310026: [7, 4], 310027: [7, 3], 310028: [7, 4], 310029: [7, 3],
            310030: [102], 310031: [1004], 310032: [104],
            310033: [0, 1003, 0], 310034: [3, 0, 0],
            310035: [2], 310036: [D('0.25')], 310037: [0],
            310038: [1], 310039: [D('1.5625')],
            **{i: [0] for i in range(310040, 310045)},
            310057: [3, 3, 4, 3], 310058: [D('3.125'), 3], 310059: [2, 4, 4],
            310060: [0], 310061: [0], 310062: [0], 310063: [7, 4], 310064: [0],
            310065: [1], 310066: [0], 310067: [0], 310068: [0],
            320000: [22], 320001: [202], 320002: [11], 320003: [22],
            320004: [119], 320005: [103], 320006: [102], 320007: [102], 320008: [10],
            320009: [7, 13], 320010: [7, 4], 320011: [7, 1], 320012: [7, 4],
            **{i: [0] for i in range(320013, 320020)},
            320020: [4], 320021: [4], 320022: [9], 320023: [9],
            320024: [-1], 320025: [-1], 320026: [1], 320027: [1], 320028: [1],
            320029: [0], 320030: [1], **{i: [D('1E-99')] for i in range(320031, 320034)},
            320034: [10], 320035: [2], 320036: [9], 320037: [3, 8],
            320038: [3, 8], 320039: [3, 8], 320045: [1, 9, 3, 4, 1],
            320046: [9, 2, 3, 4, 0], 320048: [2],
            **{i: [D('1E-50')] for i in range(320049, 320053)},
            320053: [D('-1E-50')], 320054: [D('-1E-50')],
            320055: [0], 320056: [1], 320057: [0], 320058: [1],
            320059: [0], 320060: [1], 320061: [0], 320062: [0], 320063: [0],
            330000: [2, 9], 330001: [2, 9], 330002: [8, 8], 330003: [5, 0],
            330004: [8, 8], 330005: [4, 4], 330006: [0, 2, 2, 3, 4], 330007: [0, 2, 2, 3, 4],
            330010: [9, 1], 330011: [4], 330012: [8], 330013: [5], 330018: [1, 7],
            **{i: [0] for i in range(330019, 330026)},
            330026: [-8], 330027: [-8, 1], 330028: [-8], 330029: [-8], 330030: [-8],
            330031: [1, D('1.75')], **{i: [1] for i in range(330032, 330038)},
            330038: [D('1E-50')], 330039: [1], 330040: [1], 330041: [2],
            330042: [1], 330043: [1], 330044: [2], 330045: [0],
            340000: [9], 340001: [1], 340002: [7, 3], 340003: [3, 3], 340004: [6],
            340005: [2, 3], 340006: [4, 3], 340007: [7, 3], 340008: [7, 4],
            340009: [7, 6], 340010: [7, 6], **{i: [0] for i in range(340011, 340021)},
            340021: [7, 4], 340022: [7, 6], 340023: [7, 1], 340024: [7, -1],
            340025: [7, D('0.66666666')], 340026: [7, 1], 340027: [7, 23],
            340028: [7, 253, 3], 340029: [7, 2503, 2],
            340030: [-8], 340031: [-8], 340032: [-8], 340033: [-1], 340034: [1],
            340035: [0], 340036: [D('1E-51')], 340037: [0],
            **{i: [1] for i in range(340038, 340044)}, 340044: [0], 340045: [1],
            340046: rolls, 340047: [int(n > 4) for n in rolls], 340048: [int(n == 4) for n in rolls],
            340049: [min(n, 5) for n in rolls], 340050: [max(n, 5) for n in rolls],
            340051: [abs(n - 5) for n in rolls],
            **{i: [n % 2 for n in rolls] for i in range(340052, 340055)},
            340066: [1], 340067: [1], 340068: [0], 340069: [1],
            340070: [1, 0], 340071: [0, 0], 340072: [1], 340073: [D('8.1E99')],
            340074: [-1], 340075: [D('0.99999998')],
            340076: [D('0.5'), D('0.5')], 340077: [1], 340078: [5], 340079: [3],
            350001: [7, 3], 350002: [7, 4], 350003: [D('-1E-50')],
            350004: [123], 350005: [123], 350006: [1], 350007: [0],
            350010: [-8], 350011: [-1], 350012: [1], 350013: [1], 350014: [1],
            350015: [int(n > 4) for n in rolls], 350016: [n % 4 for n in rolls],
            350017: [n % 2 for n in rolls], 350019: [2], 350020: [5], 350021: [1],
            350022: [1], 350023: [0], 350027: [9], 350030: [9], 350032: [1],
            350033: [-4, 0], 350034: [0], 350035: [1], 350036: [7, 6], 350037: [7, 6],
            350038: [-3, 0], 350039: [2, D('0.25')],
            360001: [1], 360004: [7, 5], 360005: [7, 4], 360006: [7, 1],
            360007: [7, D('-1E-8')], 360008: [0], 360009: [1], 360010: [123],
            360011: [123], 360012: [1], 360013: [1], 360014: [-1],
            360015: [min(n, 4) for n in series], 360016: [n // 4 for n in series],
            360017: [(n - 1) % 2 for n in series], 360018: [3],
            360019: [D('2.25'), D('2.25')], 360020: [2, 0], 360021: [0, 0],
            360022: [0], 360023: [0], 360024: [1], 360026: [4], 360029: [4],
            360030: [7, 4], 360031: [7, 5], 360032: [7, 3], 360033: [7, 6],
            360034: [7, 0], 360035: [7, -100000000], 360036: [1], 360037: [123],
            360038: [123], 360039: [123], 360040: [D('1E-99')], 360041: [-1],
            360042: [D('1E-99')], 360043: [max(n, 4) for n in series],
            360044: [(n + 1) % 2 for n in series], 360045: [0],
            360046: [7], 360047: [D('1.25')],
            370001: [77], 370002: [44], 370003: [117], 370004: [40],
            370005: [17], 370006: [41], 370007: [92], 370008: [12], 370009: [11],
            370010: [97], 370011: [12], 370012: [7], 370023: [6],
            370027: [7, 5], 370028: [7, 5], 370029: [7, 4], 370030: [7, 4],
            370031: [7, 4], 370032: [7, 3], 370033: [7, 4], 370034: [7, 4],
            370035: [7, 3], 370036: [1], 370037: [1], 370038: [-1], 370039: [1],
            370040: [-1], 370041: [-1], 370042: [1], 370043: [D('1.9999999')],
            370044: [1], 370045: [D('0.9999999')], 370046: [1023], 370047: [123],
            370048: [123], 370049: [(n - 1) % 3 for n in series],
            370050: [int(n % 3 == 1) for n in series], 370051: [int(n % 3 == 2) for n in series],
            370052: [(n + 1) // 2 for n in series], 370053: [n // 2 for n in series],
            370054: [n // 2 for n in series], 370055: [int(n > 4) for n in series],
            370056: [(n > 4) - (n < 4) for n in series],
            370057: [min(n + 1, 5) for n in series], 370058: [n // 4 for n in series],
            370059: [n % 2 for n in series], 370060: [abs(n - 4) for n in series],
            370061: [D(n % 2) / 2 for n in series], 370062: [n % 2 for n in series],
            370063: [(n + 1) % 3 for n in series], 370064: [1 + n % 2 for n in series],
            370065: [0], 370066: [0], 370067: [0], 370068: [D('2.25')],
            370069: [6, 0, 0], 370070: [(n + 1) // 2 for n in series],
            370071: [20, 2], 370072: [D('0.25')],
        }
        cases = [case for case in read_cases(REGRESSIONS) if not case.diagnostic]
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

    def test_values_across_calls_and_stops(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for body, inputs, displays in [
                ('halt(bit_set(8.02, 7) == bit_mask(0))', [], [0]),
                ('halt(bit_set(8.02, 7) != bit_mask(0))', [], [1]),
                ('a[2] = bit_set(8.02, 7)\nhalt(a[2] == 8.1)', [], [0]),
                ('fn bits() { return bit_set(8.02, 7) }\n'
                 'match bits() {\n bit_mask(0) => halt(1)\n otherwise => halt(0)\n}', [], [0]),
                ('halt(-sqr(read()))', ['1E-8'], [None, D('-1E-16')]),
                ('x = read()\nhalt(-sqr(x) * 1E50)', ['1E-50'], [None, D('-1E-50')]),
                ('x = read()\nhalt((-sqr(x)) / 1E-50)', ['1E-50'], [None, D('-1E-50')]),
                ('halt(-abs(read()))', ['-1E-8'], [None, D('-1E-8')]),
                ('x = read()\nif x { halt(9) }\nx = read()\nhalt(2)', [0, 3], [None, None, 2]),
                ('if x { pause(8) }\nhalt(read())', [3], [8, None, 3]),
                ('const K = 1\npause(1)\nif K == 2 { pause(8) }\nhalt(read())', [3], [1, None, 3]),
                ('if x { pause(8) } else { pause(9) }\nx = int(read())\nhalt(x)', [3], [8, 3]),
                ('pause(7)\nhalt(x ^ 2 + read())', [3], [7, 7]),
                ('fn square(p) { return p * p }\npause(7)\nhalt(square(x) + read())',
                 [3], [7, 7]),
                ('fn ask(p) { return read() + p }\npause(7)\nhalt(ask(x + 1))', [3], [7, 6]),
                ('fn ask(p) { return read() }\npause(7)\nhalt(ask(2))', [3], [7, 3]),
                ('fn unused(a) { return a }\nhalt(4)', [], [4]),
                ('halt("1E2")', [], ['1Е2']), ('halt("O1")', [], ['01']),
                ('halt(" 1 ")', [], ['1']), ('halt(1, 12 + sin(0):02)', [], [112]),
                ('x = read()\nhalt(x ^ 2 == 0)', ['1E-50'], [None, 0]),
                ('x = read()\nhalt((x ^ 2) * 1E99)', ['1E-99'], [None, D('1E-99')]),
                ('x = read()\ni = read()\nhalt(digit_set(x, i, 2))',
                 [-99999999, 8], [None, None, 10000001]),
                *((f'{name} = 7\nhalt({name})', [], [7]) for name in ['board', 'const', 'fn'])]:
            with self.subTest(body=body):
                fields = 'x: packed = 2\ni: packed\na: packed[1..2]\nboard: packed\nconst: packed\nfn: packed'
                source = f'program Probe {{\nstate {{\n{fields}\n}}\n{body}\n}}'
                case = Case(0, source, inputs, [], [])
                self.assertEqual([s.display for s in case.execute().stops], displays)
                row = trial(worker, case)
                self.assertFalse(row['errors'], row)

    def test_documented_examples(self):
        readme = (Path(__file__).resolve().parents[2] / 'examples' / 'README.md').read_text()
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for name, inputs, expected in [('SlotRoll', [], [4, 6, 9, 1, 8, 9, 4, 6]),
                                       ('RoundRoll', [], [2, 3, 5, 1, 4]),
                                       ('MirrorSlots', [0], [None, 77]),
                                       ('MirrorSlots', [1], [None, 44]),
                                       ('FlipSlots', [0], [None, 12]),
                                       ('FlipSlots', [1], [None, 11]),
                                       ('PromptLabel', [1], [7, 3]),
                                       ('PromptLabel', [2], [7, 4]),
                                       ('LastDigit', ['0.99999999'], [None, D('1.9999999'), 2]),
                                       ('ProductSign', ['1E-50'] * 2, [None, None, -1, 1]),
                                       ('HalfFields', [23], [None, 1023]),
                                       ('ClearMark', [11, 0], [None, None, 0]),
                                       ('AddAnswer', [3], [7, 5]),
                                       ('AdjustAnswer', [3], [7, 5]),
                                       ('SubtractInputs', [3, 3], [None, None, 0]),
                                       ('SubtractInputs', [3, 2], [None, None, 5]),
                                       ('FieldWidth', [2], [None, 102, 123]),
                                       ('ExactScore', [4, 2], [None, None, D('2.25'), 4]),
                                       ('SmallSign', ['1E-99'], [None, 1, 1]),
                                       ('SmallSign', ['-1E-99'], [None, -1, -1]),
                                       ('AnswerChain', [3, 3], [7, 5, 7, None, 5]),
                                       ('Widths', [], [111, D('1.02')]),
                                       ('FlagAnswer', [3], [7, 4]),
                                       ('FixedPower', [-2], [None, -8]),
                                       ('Skip', [0, 3], [None, 7, 3]),
                                       ('Skip', [2, 3, 5], [None, 7, None, None, 6]),
                                       ('KeepAnswer', [3], [None, 3, 3]),
                                       ('Manual', [3, 5], [7, 4, -2]),
                                       ('Mixed', [1], [None, 1]),
                                       ('Mixed', [2], [None, 1]),
                                       ('SmallProduct', ['1E-50'], [None, 0, D('1E-51'), -1]),
                                       ('MaskExit', [1], [None, 0]),
                                       ('MaskExit', [0], [None, 3]),
                                       ('MaskChoice', [1], [None, 7, 0]),
                                       ('MaskChoice', [0], [None, 7, 1]),
                                       ('DecimalFields', [], [D('1.2'), D('1.1'), 'L,0']),
                                       ('NestedAnswer', [3], [7, 6]),
                                       ('SeparateAnswer', [3], [7, None, 3]),
                                       ('LastStep', [], [7, 6, 0]),
                                       ('RunningSum', [], [2, 9]),
                                       ('BranchCopy', [1], [None, 8, 8]),
                                       ('BranchCopy', [0], [None, 5, 0]),
                                       ('CubeInput', [-2, 1], [None, None, -8]),
                                       ('VisibleMarks', [], [2]),
                                       ('MaskLocations', [], [0, 0, 0]),
                                       ('PointCells', [], ['1 2,3', D('0.5')]),
                                       ('SmallWord', ['1E-50'], [None, 0, D('1E-50')]),
                                       ('CompareMasks', [], [0]),
                                       ('LiteralCells', [], ['1Е2', '01', '1'])]:
            with self.subTest(name=name):
                source = re.search(r'program ' + name + r' \{.*?\n\}', readme, re.S)[0]
                if name in ('SlotRoll', 'RoundRoll'):
                    stops = [Stop('pause', D(n), draws=i + 1) for i, n in enumerate(expected)]
                else:
                    stops = Interpreter(source, inputs).run().stops
                    self.assertEqual([s.display for s in stops], expected)
                for mode in (False, True):
                    result = worker.run(source, stops, mode)
                    self.assertIsNone(check(stops, result), str(result))

    def test_generated_interactions(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for body, inputs, draws, displays in [
                ('x = read()\npause(!r)\ny = read()\npause(-sqr(y))\nhalt(sign(y) + x)',
                 [0, '-1E8'], [], [None, 0, D('-1E16'), -1]),
                ('x = read()\ny = read()\nr = x + r\nif sum(r, x) { r += frac(x / 2) } '
                 'else { r -= x }\npause(r)\nhalt(!(abs(frac(r / 2))))',
                 [5, 1], [], [None, None, D('10.5'), 0]),
                ('x = read()\ny = read()\nr = 1 - random(2..2)\nhalt(frac(sign(r) / 4) % 4)',
                 [3, 5], ['0.4'], [None, None, D('-0.25')]),
                ('x = read()\nx = x ^ 2\npause(x)\nhalt(x * 1E50)', ['1E-50'], [], [None, 0, 0])]:
            source = ('program Probe {\nstate {\nx: packed\ny: packed\nr: packed = 5\n}\n'
                      + body + '\n}')
            with self.subTest(body=body):
                case = Case(0, source, inputs, draws, [])
                self.assertEqual([s.display for s in case.execute().stops], displays)
                row = trial(worker, case)
                self.assertFalse(row['errors'], row)

    def test_extrema_through_parameters(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        # Both repeated and nested integer calls must fit the stock window.
        # A previous call with an integer must not constrain a later decimal.
        for initial, body, inputs, visible in [
                (4, 'fn f(t) { return t - x }\nx = read()\ny = read()\nr -= sum(x, r)\n'
                 'r -= f(min(f(r), f(r)))\npause(grid_norm(x, 2))\npause(r)\n'
                 'halt(min(f(r), f(r)) == sqr(3))', [3, 3], [1, 6, 0]),
                (1, 'fn f(t) { return t + t }\nx = read()\ny = read()\nr = sqr(x)\n'
                 'match x {\n1, 3 => r += max(y, r)\notherwise => r -= r\n}\n'
                 'r += f(r * f(x))\nhalt(r == abs((x % 4) < f(x)))', [4, 4], [0]),
                (1, 'fn f(t) { return t }\npause(f(2))\nr = read()\nhalt(min(f(r), 10))',
                 ['1E-99'], [2, D('1E-99')])]:
            with self.subTest(body=body):
                fields = f'x: counter 1..5\ny: counter 1..5\nr: packed = {initial}'
                source = f'program Probe {{\nstate {{\n{fields}\n}}\n{body}\n}}'
                case = Case(0, source, inputs, [], [])
                self.assertEqual([s.display for s in case.execute().stops
                                  if s.display is not None], visible)
                row = trial(worker, case)
                self.assertFalse(row['errors'], row)

    def test_roll_stream_after_copy_or_call(self):
        # The draw count alone cannot detect an RNG stuck on the first roll.
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        rolls = [4, 6, 9, 1, 8, 9, 4, 6]
        for field, init in [('a: packed[1..2]', 'a[2] = random(1..9)'),
                            ('a: packed', 'a = random(1..9)\nn = a'),
                            ('a: packed[1..2]', 'a[2] = random(1..9)\nn = a[2]'),
                            ('', 'n = roll()')]:
            for expression, expected in [('int(n)', rolls), ('abs(-n)', rolls),
                                         ('n % 2', [v % 2 for v in rolls]),
                                         ('!(n % 2)', [int(v % 2 == 0) for v in rolls]),
                                         ('int(0.5 * n)', [v // 2 for v in rolls]),
                                         ('int(n * 0.5)', [v // 2 for v in rolls]),
                                         ('int(n / 2)', [v // 2 for v in rolls])]:
                if init == 'a[2] = random(1..9)':
                    expression = re.sub(r'\bn\b', 'a[2]', expression)
                source = (f'program Rolls {{\nstate {{\nn: packed\n{field}\n}}\n'
                          'fn roll() { return random(1..9) }\n'
                          f'loop {{\n{init}\npause({expression})\n}}\n}}')
                events = [Stop('pause', D(n), draws=i + 1) for i, n in enumerate(expected)]
                for mode in (False, True):
                    with self.subTest(init=init, expression=expression, no_search=mode):
                        result = worker.run(source, events, mode)
                        self.assertIsNone(check(events, result), str(result))

    def test_roll_stream_after_an_unrelated_store(self):
        # Recorded on a reset ROM with pause(n) right after random(1..9).
        # A redundant fraction instruction can change every subsequent draw.
        stream = ('469189464167449179393976116174779463999177771971'
                  '994146446946169177764146416944764793939761161747')
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        rolls = list(map(int, stream))
        odd = [n % 2 for n in rolls]
        even = [1 - n for n in odd]
        for store, expression, expected in [
                ('n = random(1..9)\nx = 2', 'int(n)', rolls),
                ('n = random(1..9)\nx = n', 'int(n)', rolls),
                ('n = random(1..9)\nx = n', 'int(x)', rolls),
                ('n = random(1..9)', '!!(n % 2)', odd),
                ('n = roll()', '!!(n % 2)', odd),
                ('n = random(1..9)', '1 - (n % 2)', even),
                ('n = roll()', '1 - (n % 2)', even),
                ('', 'int(random(1..9) * 0.5)', [v // 2 for v in rolls]),
                ('', 'int(0.5 * random(1..9))', [v // 2 for v in rolls]),
                ('n = random(1..9)', '!!odd(n)', odd),
                ('n = random(1..9)', '!odd(n)', even),
                ('a[1] = random(1..9)', 'min(a[1], 9)', rolls),
                ('a[1] = random(1..9)', 'max(a[1], 1)', rolls),
                ('', 'random(1..9) > 4', [int(v > 4) for v in rolls]),
                ('', '1 == random(1..9)', [int(v == 1) for v in rolls]),
                ('', 'int(roll())', rolls),
                ('', 'abs(-roll())', rolls),
                ('', 'min(roll(), 9)', rolls),
                ('n = random(1..9)', 'int(int(n / 2) / 2)', [v // 4 for v in rolls]),
                ('n = random(1..9)', 'int(n * 5 / 10)', [v // 2 for v in rolls]),
                ('a[i] = random(1..9)', 'a[i] % 10', rolls),
                ('a[i] = random(1..9)', 'grid_norm(a[i], 10)', rolls),
                ('a[i] = random(1..9)', 'a[i] % 2', odd)]:
            source = ('program Series {\nstate {\nx: packed\nn: packed\na: packed[1..2]\n'
                      'i: counter 1..2 = 1\n}\n'
                      'fn odd(t) { return t % 2 }\nfn roll() { return random(1..9) }\n'
                      f'loop {{\n{store}\npause({expression})\n}}\n}}')
            events = [Stop('pause', D(n), draws=i + 1) for i, n in enumerate(expected)]
            for mode in (False, True):
                with self.subTest(store=store, expression=expression, no_search=mode):
                    self.assertIsNone(check(events, worker.run(source, events, mode)))

    def test_mask_arguments_and_exit_paths(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        value = 'bit_set(8.02, 7)'
        store = 'fn fill(m) { x = m }\n'
        compare = 'fn same() { return x == 8.1 }\n'
        for body, inputs, expected in [
                (store + f'fill({value})\nhalt(x == 8.1)', [], [0]),
                (store + f'fn put() {{ fill({value}) }}\nput()\nhalt(x == 8.1)', [], [0]),
                (compare + f'x = {value}\nhalt(same())', [], [0]),
                (compare + 'x = 8.1\npause(same())\nx = 0.1\nhalt(same())', [], [1, 0]),
                (store + compare + f'fill({value})\nhalt(same())', [], [0]),
                ('fn finish() { halt(3) }\n'
                 f'if read() {{ x = {value} }} else {{ finish() }}\nhalt(x == 8.1)', [1], [0])]:
            with self.subTest(body=body):
                source = 'program Transfer {\nstate { x: packed = 0 }\n' + body + '\n}'
                case = Case(0, source, inputs, [], [])
                self.assertEqual([s.display for s in case.execute().stops
                                  if s.display is not None], expected)
                result = trial(worker, case)
                self.assertFalse(result['errors'], result)

    def test_prompt_answer_precedes_flag_argument(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        source = ('program Input {\nstate { x: packed = 0 }\nfn id(n) { return n }\n'
                  'pause(7)\nhalt(id(!x) + read())\n}')
        events = [Stop('pause', D(7), D(3)), Stop('halt', D(4))]
        for mode in (False, True):
            self.assertIsNone(check(events, worker.run(source, events, mode)))

    def test_static_diagnostics(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for body, message in [
                ('fn unused() { return 0 && typo }\nhalt(1)', 'typo'),
                ('fn unused() { return 1 || typo }\nhalt(1)', 'typo'),
                ('halt(bit_mask(-1))', '0..27'),
                ('halt(bit_mask(1.5))', '0..27'),
                ('halt(bit_set(8, 28))', '0..27'),
                ('a[packed_score(0, 1, 0)] = 8\nhalt(i)', '1..2'),
                ('f = 2 + packed_score(0, 1, 0)\nhalt(f)', '0..1'),
                ('halt(1, 12 + sin(0):1)', 'does not fit'),
                ('halt(1, 12 + (cos(0) - 1):1)', 'does not fit'),
                ('halt("-01")', 'display-width'),
                ('halt("-0 1")', 'display-width'),
                ('halt("O 1")', 'display-width'),
                ('fn read() { return 7 }\nhalt(read())', 'reserved'),
                *((f'match i {{\n0 => halt(1)\n{label} => halt(2)\notherwise => halt(3)\n}}',
                   'Duplicate match') for label in ('ln(1)', 'sqrt(0)', '0 ^ 2')),
                ('a[sin(0)] = 8\nhalt(i)', '1..2'),
                ('a[cos(0) / 2] = 8\nhalt(i)', '1..2'),
                ('a[1 - random(1..1)] = 8\nhalt(i)', '1..2'),
                ('for i in 99999999..99999999 { pause(i) }\nhalt(0)', 'cannot advance'),
                ('for i in -99999999..-99999999 step -1 { pause(i) }\nhalt(0)', 'cannot advance')]:
            source = ('program Check {\nstate {\nf: flag\ni: packed = 6\n'
                      'a: packed[1..2] = [1, 2]\n}\n' + body + '\n}')
            for mode in (False, True):
                with self.subTest(body=body, no_search=mode):
                    result = worker.run(source, [Stop('halt', None)], mode)
                    self.assertIn(message, result.get('error', ''))

    def test_mixed_mask_return(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for numeric, key, answer in [('7.1', 1, 0), ('8.1', 1, 1), ('7.1', 2, 0)]:
            for body in ('pause(8.1 == pick(read()))\nhalt(n)',
                         'if pick(read()) != 8.1 { pause(0) } else { pause(1) }\nhalt(n)'):
                source = ('program Mixed {\nstate {\nx: packed\nn: packed = 0\n}\n'
                          'fn pick(t) {\nn++\nif t == 1 { return x }\nreturn bit_set(8.02, 7)\n}\n'
                          f'x = read()\n{body}\n}}')
                with self.subTest(numeric=numeric, key=key, body=body):
                    case = Case(0, source, [numeric, key], [], [])
                    self.assertEqual([s.display for s in case.execute().stops], [None, None, answer, 1])
                    self.assertFalse(trial(worker, case)['errors'])

    def test_computed_line_query(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        source = ('program Computed {\nboard f(0..9, 0..9)\n'
                  'state {\nm: cells(f) = 0\nt: coord(f)\n}\n'
                  't = read()\nm += 99\nhalt(line_count(m, t + 1))\n}')
        for key, answer in [(21, 1), (22, 0)]:
            with self.subTest(key=key):
                case = Case(0, source, [key], [], [])
                self.assertEqual([s.display for s in case.execute().stops], [None, answer])
                self.assertFalse(trial(worker, case)['errors'])

    def test_inert_loop_preserves_observable_steps(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for header, body, inputs, answer in [
                ('1..3 step 2', 'if i == x { continue }\nr -= (r < r)', [], [5, 5]),
                ('6..2 step -2', 'if i == x { continue }\nr += 0', [], [0, 5]),
                ('2..1', 'if i == x { continue }\nr += 0', [], [2, 5]),
                ('1..3', 'if i == x { break }\nr -= 0', [], [2, 5]),
                ('1..2', 'if read() { continue }\nr -= 0', [1, 0], [None, None, 3, 5]),
                ('1..3', 'if i == x { continue }\nr += i', [], [4, 9])]:
            source = ('program Steps {\nstate {\ni: packed\nx: packed = 2\nr: packed = 5\n}\n'
                      f'for i in {header} {{\n{body}\n}}\npause(i)\nhalt(r)\n}}')
            with self.subTest(header=header, body=body):
                case = Case(0, source, inputs, [], [])
                self.assertEqual([s.display for s in case.execute().stops], answer)
                self.assertFalse(trial(worker, case)['errors'])

    def test_terminal_extrema_keep_effects_and_live_fields(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for action, y, draws, answer in [
                ('match y {\n1 => r = 0\notherwise => r += x\n}', 1, [], 0),
                ('r = f(x)', 3, [], 2),
                ('r = random(5..9)', 3, ['0.4'], 4),
                ('r = 8\nx = y', 3, [], 3),
                ('r = 1\nr += 5 - x', 3, [], 2)]:
            source = ('program Bound {\nstate {\nx: counter 1..5\ny: counter 1..5\n'
                      'r: packed = 5\n}\nfn f(t) {\ny = 1\nreturn 5\n}\n'
                      'x = read()\ny = read()\n' + action + '\nhalt(min(min(r, x), y + y))\n}')
            with self.subTest(action=action):
                case = Case(0, source, [4, y], draws, [])
                self.assertEqual(case.execute().stops[-1].display, answer)
                self.assertFalse(trial(worker, case)['errors'])

    def test_digit_bound_at_tiny_orders_and_adjacent_decimals(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for formula, sign in [('min(x * y, -2)', -1), ('max(2, x * y)', 1)]:
            source = ('program Digit {\nstate {\nx: packed\ny: packed\n}\n'
                      'x = read()\ny = read()\nhalt(' + formula + ')\n}')
            for x, y, expected in [('4E-50', '1E-50', '2'), ('1.9999999', '1', '2'),
                                   ('2', '1', '2'), ('2.0000001', '1', '2.0000001')]:
                with self.subTest(formula=formula, x=x):
                    case = Case(0, source, [str(sign * D(x)), y], [], [])
                    self.assertEqual(case.execute().stops[-1].display, sign * D(expected))
                    self.assertEqual(trial(worker, case)['errors'], [])

    def test_single_trip_exit_and_volatile_remainder(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for key in (1, 4):
            for end in (1, 2):
                body = ('state {\nx: counter 1..5\ni: counter 0..5\nr: packed = 3\n}\n'
                        'x = read()\nfor i in 1..' + str(end) + ' {\nif i == x { break }\n'
                        'r = min(r, i)\n}\nr += max(0.5, r)\nhalt(10 * i + r)')
                case = Case(0, 'program Range {\n' + body + '\n}', [key], [], [])
                with self.subTest(key=key, end=end):
                    answer = 16 if key == 1 else 10 * (end + 1) + 2
                    self.assertEqual(case.execute().stops[-1].display, answer)
                    self.assertEqual(trial(worker, case)['errors'], [])
        case = Case(0, 'program Volatile {\nhalt((read() % 2) > 1)\n}', [5], [], [])
        self.assertEqual(trial(worker, case)['errors'], [])

    def test_evaluated_prefix_and_index_writes(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for condition, changes in [('if 1 && 0 { fix() }', False),
                                   ('unless 1 && 1 { fix() }', False),
                                   ('if 1 || fix() { n++ }', False),
                                   ('if fix() && 0 { n++ }', True),
                                   ('if 1 && 1 { fix() }', True)]:
            source = ('program Reach {\nstate {\na: packed[0..1] = [1, 2]\n'
                      'k: packed = 2\nn: packed = 0\n}\nfn fix() {\nk = 1\nreturn 1\n}\n'
                      + condition + '\na[k] = 9\nk = 1\nhalt(a[1])\n}')
            case = Case(0, source, [], [], [], diagnostic=None if changes else "Index 'k' for 'a'")
            with self.subTest(condition=condition):
                if changes:
                    self.assertEqual(case.execute().stops[-1].display, 9)
                self.assertEqual(trial(worker, case)['errors'], [])

    def test_unreachable_call_needs_no_prompt_flag(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for action in ['y++', 'y = read()']:
            source = ('program Skip {\nstate {\nx: packed = 0\ny: packed = 2\n}\n'
                      'fn inc() {\n' + action + '\nreturn y\n}\npause(7)\n'
                      'halt((x && inc()) + read())\n}')
            case = Case(0, source, [3], [], [])
            with self.subTest(action=action):
                self.assertEqual([s.display for s in case.execute().stops], [7, 3])
                row = trial(worker, case)
                self.assertEqual(row['errors'], [])
                for mode in ('normal', 'noSearch'):
                    self.assertLessEqual(row[mode]['size'], 7)

    def test_observable_prefix_before_a_pause(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for action, keys, draws, answer in [('r = read()', [3], [], 2),
                                           ('r = random(1..9)', [], ['0.4'], 2),
                                           ('r = touch()', [], [], 4),
                                           ('if read() { r++ }', [1], [], 2)]:
            source = ('program Observe {\nstate {\ny: packed = 2\nr: packed = 1\n}\n'
                      'fn touch() {\ny = 4\nreturn 1\n}\n' + action +
                      '\nr = y\npause(r)\nhalt(max(r, y))\n}')
            case = Case(0, source, keys, draws, [])
            with self.subTest(action=action):
                self.assertEqual([s.display for s in case.execute().stops[-2:]], [answer, answer])
                self.assertEqual(trial(worker, case)['errors'], [])

    def test_live_writes_invalidate_initial_values(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for body, keys, answer in [
                ('state { a: packed[0..1] = [1, 2] }\na[1] = 0\na[a[1]] = 9\nhalt(a[0])', [], 9),
                ('state { i: counter 1..9 = 1 }\ni = i - 1\nhalt(max(i, 9))', [], 9),
                ('state {\ni: counter 1..9 = 1\nj: counter 1..9 = 2\n}\n'
                 'i--\nj = i\nhalt(max(j, 1))', [], 1),
                ('state {\nk: counter 2..3 = 2\nx: flag\n}\nk--\nx = k\nhalt(x)', [], 1),
                ('state {\na: packed[1..2] = [3, 4]\nb: packed[1..2] = [2, 1]\n}\n'
                 'b[1] = read()\na[b[1]] = 2\nhalt(a[1])', [1], 2)]:
            with self.subTest(body=body):
                case = Case(0, 'program Write {\n' + body + '\n}', keys, [], [])
                self.assertEqual(case.execute().stops[-1].display, answer)
                self.assertFalse(trial(worker, case)['errors'])

    def test_field_width_across_enumeration_limit(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        # 0..255 can be enumerated. The next domain needs a range proof.
        for limit in [255, 256]:
            header = ('program Width {\nstate {\nx: counter 0..'
                      + str(limit) + '\n}\nx = read()\n')
            for expr in ['x / 2 + x / 2', 'sum(x / 2, x / 2)']:
                source = header + f'halt(1, {expr})\n}}'
                for x in [0, 23, limit]:
                    case = Case(0, source, [x], [], [])
                    with self.subTest(limit=limit, expr=expr, x=x):
                        self.assertEqual(case.execute().stops[-1].display, 1000 + x)
                        self.assertEqual(trial(worker, case)['errors'], [])

    def test_negated_counter_update(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        # Fresh case 50445. A guaranteed nonzero read makes the update
        # redundant, while the two keyboard stops are still observable.
        source = """program Trial {
state {
  x: counter 1..5
  y: counter 1..5
  r: packed = 4
}
fn f(t) { return t - y }
x = read()
y = read()
r += !(x)
match r {
  1, 3 => r = min(y, r)
  otherwise => r -= y
}
r += f(frac((f(4)) / 4))
halt(r + (sum(max(f(4), sum(y, x)), f(4))))
}
"""
        for x, y in [(4, 3), (1, 1), (5, 5)]:
            case = Case(50445, source, [x, y], [], [])
            answer = 8 - 3 * y + D(4 - y) / 4 + max(4 - y, y + x)
            with self.subTest(x=x, y=y):
                self.assertEqual([s.display for s in case.execute().stops], [None, None, answer])
                row = trial(worker, case)
                self.assertEqual(row['errors'], [])
                for mode in ('normal', 'noSearch'):
                    self.assertLessEqual(row[mode]['size'], 74)
        for before in ['x--\n', 'x = x - 1\n']:
            # A counter can roll over. Do not retain the nonzero proof
            # after an update, even if its declared lower bound is one.
            changed = ('program Changed {\nstate {\nx: counter 1..5\nr: packed = 4\n}\n'
                       'x = read()\n' + before + 'r += !x\nhalt(r)\n}')
            case = Case(0, changed, [1], [], [])
            with self.subTest(before=before):
                self.assertEqual(case.execute().stops[-1].display, 5)
                self.assertEqual(trial(worker, case)['errors'], [])

    def test_selected_slot_and_signed_joins(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        cases = {c.index: c for c in read_cases(REGRESSIONS)}
        bank = cases[370071]
        # After changing the index the old element's lower bound is lost.
        source = bank.source.split('r += a[i]')[0] + 'i = 3 - i\nhalt(min(a[i], 9))\n}'
        for i in [1, 2]:
            case = replace(bank, inputs=[1, 2, i], source=source)
            with self.subTest(slot=i):
                self.assertEqual(case.execute().stops[-1].display, 5 if i == 1 else 3)
                self.assertEqual(trial(worker, case)['errors'], [])
        signed = cases[370072]
        # A nonexhaustive match can leave r positive. The default may
        # only eliminate this incoming value when it really exists.
        for default, inputs, answer in [
                (True, [3, 3], D('1.25')), (True, [2, 4], D('0.25')),
                (False, [2, 4], D('11')), (False, [3, 3], D('1.25'))]:
            source = signed.source
            if not default:
                source = source.replace('  otherwise => r -= r\n', '')
            case = replace(signed, inputs=inputs, source=source)
            with self.subTest(default=default, inputs=inputs):
                self.assertEqual(case.execute().stops[-1].display, answer)
                self.assertEqual(trial(worker, case)['errors'], [])

    def test_address_across_calls_and_branches(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        header = ('program Address {\nstate {\na: packed[0..1] = [4, 7]\n'
                  'i: counter 0..1\nk: packed = 2\n}\n'
                  'fn other() { return a[1 - i] }\n'
                  'fn proxy() { return other() }\n'
                  'fn shift() {\ni = 1 - i\nreturn i\n}\n'
                  'i = read()\n')
        for i in [0, 1]:
            for body, answer in [
                    ('a[i] = proxy()', [77, 44][i]),
                    ('a[i] = shift()', [17, 40][i]),
                    ('if i { k = a[i] }\na[i] = 9', [97, 49][i]),
                    ('k = a[i]\nif i { i = 0 }\na[i] = 9', 97),
                    ('if i { k = 1 } else { k = 0 }\na[k] = 9', [97, 49][i])]:
                source = header + body + '\nhalt(10 * a[0] + a[1])\n}'
                case = Case(0, source, [i], [], [])
                with self.subTest(body=body, i=i):
                    self.assertEqual(case.execute().stops[-1].display, answer)
                    self.assertEqual(trial(worker, case)['errors'], [])

    def test_index_changes_between_accesses(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        header = ('program Address {\nstate {\na: packed[0..1] = [4, 7]\n'
                  'i: counter 0..1\nt: packed\n}\n'
                  'fn flip() {\ni = 1 - i\nreturn i\n}\n'
                  'fn proxy() { return flip() }\ni = read()\n')
        # Vary the source, intervening call and consumer independently.
        for i, first, last, call, op in product(range(2), range(2), range(2),
                                               ['flip()', 'proxy()'], ['read', '=', '+=']):
            cells = [4, 7]
            value = cells[i ^ first] + (1 - i)
            pos = (1 - i) ^ last
            left, right = [('a[i]', 'a[1 - i]')[k] for k in (first, last)]
            source = header + f't = {left}\nt += {call}\n'
            if op == 'read':
                source += f'halt(t + {right})\n}}'
                answer = value + cells[pos]
            else:
                source += f'{right} {op} t\nhalt(10 * a[0] + a[1])\n}}'
                cells[pos] = value if op == '=' else cells[pos] + value
                answer = 10 * cells[0] + cells[1]
            with self.subTest(i=i, left=left, right=right, call=call, op=op):
                case = Case(0, source, [i], [], [])
                self.assertEqual(case.execute().stops[-1].display, answer)
                self.assertEqual(trial(worker, case)['errors'], [])

    def test_invalid_index_requires_all_reaching_paths(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        for body, error in [
                ('if read() { k = 3 } else { k = 2 }', True),
                ('if read() { k = 1 } else { k = 2 }', False),
                ('if read() { k = 1 } else { halt(0) }', False),
                ('if read() { k = 3 } else { halt(0) }', True)]:
            source = ('program Join {\nstate {\na: packed[0..1] = [4, 7]\nk: packed = 2\n}\n'
                      + body + '\na[k] = 9\nhalt(a[1])\n}')
            case = Case(0, source, [1], [], [], diagnostic="Index 'k' for 'a'" if error else None)
            with self.subTest(body=body):
                if not error:
                    self.assertEqual(case.execute().stops[-1].display, 9)
                self.assertEqual(trial(worker, case)['errors'], [])

    def test_pinned_counterexamples(self):
        worker = Worker(Path(os.environ['MKPRO_SEMANTIC_RUNNER']).resolve())
        self.addCleanup(worker.close)
        # Normal and no-search budgets for compact equivalents.
        limits = {330031: (25, 25), 340052: (15, 17), 350019: (27, 31), 350020: (13, 13),
                  350021: (26, 29), 350033: (24, 26), 350038: (90, 100), 350039: (55, 66),
                  360018: (27, 31),
                  360019: (9, 10), 360020: (20, 20), 360021: (49, 49),
                  360022: (25, 30), 360023: (12, 15), 360046: (41, 41),
                  360047: (99, 99), 370001: (22, 22), 370002: (22, 22), 370003: (24, 24),
                  370065: (5, 5), 370066: (5, 5), 370067: (5, 5),
                  370068: (18, 18), 370071: (14, 14), 370072: (43, 43)}
        for case in read_cases(REGRESSIONS):
            with self.subTest(index=case.index):
                row = trial(worker, case)
                self.assertEqual(row['errors'], [], case.source + str(row['errors']))
                if case.index in limits:
                    for mode, budget in zip(('normal', 'noSearch'), limits[case.index]):
                        self.assertLessEqual(row[mode]['size'], budget)


if __name__ == '__main__':
    unittest.main()
