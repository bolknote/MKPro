#!/usr/bin/env python3
"""Run the MK-Pro source oracle, or compare it with compiled ROM code."""
import argparse
from dataclasses import asdict
import json
from pathlib import Path

from mkpro_reference.fuzz import fuzz
from mkpro_reference.runtime import Interpreter


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest='mode', required=True)
    ref = modes.add_parser('interpret')
    ref.add_argument('source', type=Path)
    ref.add_argument('--inputs', nargs='*', default=[])
    ref.add_argument('--draws', nargs='*', default=[])
    ref.add_argument('--stack', nargs='*', default=[], metavar='X=VALUE')
    ref.add_argument('--stops', type=int)
    gen = modes.add_parser('fuzz')
    gen.add_argument('--seed', type=int, default=26122762)
    gen.add_argument('--count', type=int, default=100)
    replay = gen.add_mutually_exclusive_group()
    replay.add_argument('--index', type=int, action='append')
    replay.add_argument('--replay', type=Path, help='saved cases.jsonl or failures.json')
    replay.add_argument('--vary-inputs', type=Path,
                        help='rerun generated boundary cases with different inputs')
    replay.add_argument('--exclude', type=Path, action='append',
                        help='skip structures from a previous corpus (repeatable)')
    gen.add_argument('--jobs', type=int, default=4)
    gen.add_argument('--runner', default='build/release/native/mkpro_semantic_runner')
    gen.add_argument('--out', default='build/semantics-fuzz')
    args = parser.parse_args()
    if args.mode == 'fuzz':
        if args.jobs < 1 or args.count < 1:
            parser.error('jobs and count must be positive')
        sources = [args.replay, args.vary_inputs, *(args.exclude or [])]
        if any(p and p.resolve().parent == Path(args.out).resolve() for p in sources):
            parser.error('choose a new output directory to keep the original corpus')
        return fuzz(args)
    machine = Interpreter(args.source.read_text(), args.inputs, draws=args.draws,
                          stack=dict(item.split('=', 1) for item in args.stack),
                          max_stops=args.stops).run()
    print(json.dumps({'stops': [asdict(s) for s in machine.stops],
                      'trace': machine.trace, 'previews': machine.previews},
                     default=str, ensure_ascii=False, indent=2))


if __name__ == '__main__':
    raise SystemExit(main())
