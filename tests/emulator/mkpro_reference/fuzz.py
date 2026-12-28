"""Differential checks against fresh MK-61 ROM instances in both lowering modes."""
import concurrent.futures
from collections import Counter
from dataclasses import asdict, replace
from decimal import Decimal
import json
import os
from pathlib import Path
import queue
import subprocess
import threading
import time

from .decimal61 import from_display
from .generator import (Case, REQUIRED_RELATIONS, alternate_inputs, corpus, generate,
                        required_pairs, shape)
from .runtime import Stop

REGRESSIONS = Path(__file__).resolve().parents[1] / 'fixtures' / 'mkpro-semantics.json'
PHASES = ('regressions', 'metamorphic', 'fresh')


class Worker:
    def __init__(self, path):
        self.path = path
        self.proc = None

    def close(self):
        if self.proc:
            self.proc.stdin.close()
            self.proc.stdout.close()
            self.proc.wait()
            self.proc = None

    def run(self, source, events, no_search):
        if not self.proc:
            self.proc = subprocess.Popen(
                [str(self.path)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
                env={**os.environ, 'MKPRO_NATIVE_LAYOUT_JOBS': '1'})
        source = source.rstrip() + '\n'
        request = f'{len(source.splitlines())} {int(no_search)} ' + ' '.join(s.key() for s in events)
        self.proc.stdin.write(request + '\n' + source)
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            self.close()
            return {'error': 'worker exited'}
        fields = line.rstrip('\n').split('\t')
        if fields[0] != 'ok':
            return {'error': ' '.join(fields[1:])}
        stops = [item.split(':', 2) for item in fields[3:]]
        if any(len(s) != 3 or s[0] not in ('P', 'H', '?') or not s[1].isdigit() for s in stops):
            return {'error': 'missing ROM stop metadata, rebuild mkpro_semantic_runner'}
        return {'size': int(fields[1]), 'setup': int(fields[2]),
                'screens': [s[2] for s in stops], 'kinds': [s[0] for s in stops],
                'draws': [int(s[1]) for s in stops]}


def check(events, result):
    if 'error' in result:
        return result['error']
    if not 0 < result['size'] <= 105 or result['setup'] > 105:
        return 'size limit'
    if len(events) != len(result['screens']):
        return 'stop count'
    if any(len(result.get(key, ())) != len(events) for key in ('kinds', 'draws')):
        return 'missing ROM stop metadata'
    for i, (stop, actual) in enumerate(zip(events, result['screens'])):
        if result['kinds'][i] != ('H' if stop.kind == 'halt' else 'P'):
            return f"stop {i+1}: wanted {stop.kind}, got {result['kinds'][i]}"
        if result['draws'][i] != stop.draws:
            return f"stop {i+1}: wanted {stop.draws} draws, got {result['draws'][i]}"
        expected = stop.display
        if expected is None:
            continue
        if isinstance(expected, Decimal):
            try:
                if from_display(actual) == expected:
                    continue
            except ValueError:
                pass
        elif isinstance(expected, str) and (
                actual == expected or (',' not in expected and actual == expected + ',')):
            continue
        return f'stop {i+1}: wanted {expected}, got {actual}'
    return None


def trial(worker, case, modes=(False, True)):
    row = run_one(worker, case, modes)
    if not case.variants:
        return row
    row['relations'] = {}
    for relation, source in case.variants.items():
        other = run_one(worker, replace(case, source=source, variants={}), modes)
        row['relations'][relation] = {k: other[k] for k in ('expected', 'normal', 'noSearch')
                                      if k in other}
        errors = other['errors']
        if source == case.source:
            errors.append('identical source')
        # This check is independent of agreement between compiler and
        # interpreter. It includes keyboard answers and cumulative RNG calls.
        if row.get('expected') != other.get('expected'):
            errors.append('source traces differ')
        for fast in modes:
            name = 'noSearch' if fast else 'normal'
            if name in row and name in other and 'expected' in row:
                # Compare the ROM traces directly as well, even if both
                # listings passed the independent per-program check.
                if observed(row[name], row['expected']) != observed(other[name], row['expected']):
                    errors.append(name + ': ROM traces differ')
        row['errors'].extend(f'{relation}: {err}' for err in errors)
    return row


def observed(result, stops):
    def screen(text, expected):
        if expected is None:  # standalone read has no specified display
            return None
        if isinstance(expected, Decimal):
            try:
                return from_display(text)
            except ValueError:
                return text
        return text if ',' in expected else text.removesuffix(',')
    return (result.get('kinds'), result.get('draws'),
            [screen(text, stop['display']) for text, stop in zip(result.get('screens', ()), stops)])


def run_one(worker, case, modes):
    row = asdict(case)
    row['errors'] = []
    if case.diagnostic:
        # A compiler crash, timeout or unrelated rejection is not a pass.
        for fast in modes:
            name = 'noSearch' if fast else 'normal'
            result = row[name] = worker.run(case.source, [Stop('halt', None)], fast)
            if case.diagnostic not in result.get('error', ''):
                row['errors'].append(f'{name}: expected diagnostic {case.diagnostic!r}')
        return row
    try:
        oracle = case.execute()
        row['expected'] = [asdict(stop) for stop in oracle.stops]
        if not oracle.stops or oracle.stops[-1].kind != 'halt':
            raise ValueError('missing final halt')
        if oracle.draw_count != len(case.draws):
            raise ValueError('unused draws')
        if next(oracle.inputs, None) is not None:
            raise ValueError('unused inputs')
    except Exception as exc:
        row['errors'].append(f'reference: {exc}')
        return row
    for fast in modes:
        name = 'noSearch' if fast else 'normal'
        row[name] = worker.run(case.source, oracle.stops, fast)
        error = check(oracle.stops, row[name])
        if error:
            row['errors'].append(name + ': ' + error)
    return row


def read_cases(path):
    # Never trust a previous oracle, generated listing or pass/fail flag.
    # Re-evaluate the exact sources even if the generator has changed.
    with path.open() as stream:
        rows = (json.loads(line) for line in stream) if path.suffix == '.jsonl' else json.load(stream)
        return [Case(row['index'], row['source'], row['inputs'], row['draws'], row['features'],
                     row.get('variants', {}), row.get('diagnostic'))
                for row in rows]


def phase_cases(args, phase):
    if phase == 'replay':
        return read_cases(args.replay)
    if phase == 'vary_inputs':
        return [alt for case in read_cases(args.vary_inputs)
                if (alt := alternate_inputs(case)) is not None]
    if phase == 'index':
        return [generate(args.seed, i) for i in args.index]
    if phase == 'regressions':
        return read_cases(REGRESSIONS)
    if phase == 'metamorphic':
        return list(required_pairs(args.seed, args.quota))
    if phase != 'fresh':
        raise ValueError(f'unknown phase {phase}')
    # Exclusions only apply to exploration. A finite template disappearing
    # here must never suppress either of the mandatory phases.
    excluded = {shape(c.source) for path in args.exclude or () for c in read_cases(path)}
    return list(corpus(args.seed, args.count, excluded))


def run_phase(args, phase, out):
    cases = phase_cases(args, phase)
    out.mkdir(parents=True, exist_ok=True)
    jobs = queue.Queue()
    shapes = len({shape(c.source) for c in cases})
    if not cases or len({c.index for c in cases}) != len(cases):
        raise ValueError('expected a nonempty corpus with distinct case indices')
    if phase == 'fresh' and shapes != args.count:
        raise ValueError('insufficient distinct program shapes')
    print(phase, len(cases), 'programs', flush=True)
    for c in cases:
        jobs.put(c)
    results, lock = [], threading.Lock()
    runner = Path(args.runner).resolve(strict=True)
    with (out / 'cases.jsonl').open('w') as stream:
        def work():
            worker = Worker(runner)
            try:
                while True:
                    try:
                        case = jobs.get_nowait()
                    except queue.Empty:
                        break
                    row = trial(worker, case)
                    with lock:
                        results.append(row)
                        print(json.dumps(row, default=str), file=stream, flush=True)
                        if row['errors']:
                            print(case.index, row['errors'][0][:110], flush=True)
                        if len(results) % 500 == 0:
                            print(time.strftime('%H:%M:%S'), len(results), '/', len(cases), flush=True)
            finally:
                worker.close()
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            list(pool.map(lambda _: work(), range(args.jobs)))
    if len(results) != len(cases):
        raise RuntimeError('missing results from worker')
    results.sort(key=lambda row: row['index'])
    failed = [r for r in results if r['errors']]
    stats = {'phase': phase, 'seed': args.seed if phase in ('fresh', 'metamorphic', 'index') else None,
             'diagnostics': sum(bool(c.diagnostic) for c in cases),
             'total': len(results), 'failed': len(failed),
             'passed': len(results) - len(failed),
             'features': Counter(x for c in cases for x in c.features),
             'shapes': shapes,
             'metamorphic': Counter(name for c in cases for name in c.variants),
             'pairs': sum(len(c.variants) for c in cases),
             'stops': sum(len(r.get('expected', [])) for r in results)}
    if phase == 'metamorphic':
        counts = stats['metamorphic']
        stats['quota'] = args.quota
        stats['under_quota'] = {name: counts[name] for name in REQUIRED_RELATIONS
                                if counts[name] < args.quota}
    inputs = [Decimal(x) for c in cases for x in c.inputs]
    stats['inputs'] = {'total': len(inputs), 'zero': inputs.count(0),
                       'negative': sum(x < 0 for x in inputs),
                       'fractional': sum(x != int(x) for x in inputs)}
    stats['draws'] = sum(len(c.draws) for c in cases)
    for mode in ('normal', 'noSearch'):
        sizes = [r[mode]['size'] for r in results if 'size' in r.get(mode, {})]
        stats[mode] = {'compiled': len(sizes), 'max': max(sizes, default=0), 'total': sum(sizes),
                       'screens': sum(len(r.get(mode, {}).get('screens', [])) for r in results)}
    (out / 'statistics.json').write_text(json.dumps(stats, indent=2) + '\n')
    (out / 'failures.json').write_text(json.dumps(failed, default=str, indent=2) + '\n')
    print(json.dumps(stats))
    return stats


def fuzz(args):
    # Explicit replay is exact: do not mix a saved run with newly generated cases.
    mode = next((name for name in ('replay', 'vary_inputs', 'index') if getattr(args, name)), None)
    phases = (mode,) if mode else PHASES if args.phase == 'all' else (args.phase,)
    root = Path(args.out)
    runs = {}
    for phase in phases:
        runs[phase] = run_phase(args, phase, root / phase if len(phases) > 1 else root)
    failed = any(r['failed'] or r.get('under_quota') for r in runs.values())
    if len(phases) > 1:
        summary = {k: sum(r[k] for r in runs.values())
                   for k in ('total', 'pairs', 'passed', 'failed', 'diagnostics')}
        summary.update(ok=not failed, phases=runs)
        (root / 'statistics.json').write_text(json.dumps(summary, indent=2) + '\n')
    return failed
