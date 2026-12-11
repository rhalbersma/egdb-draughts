#!/usr/bin/env python3
#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

"""The longest win per number of pieces in a store built by tbgen, from the .stats files its gens write (log/gen/<material>.stats,
lines "wtm|btm <tab> longest win <tab> <plies> <tab> <FEN>"). Per number of pieces the largest; of equal ones the first
material in name order, White to move before Black. Prints "<pieces> W<plies> <FEN>" per line, as longest_wins.py.

usage: longest_from_stats.py <store> [--losses]
"""

import argparse
from pathlib import Path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('store')
    ap.add_argument('--losses', action='store_true', help='the longest loss instead')
    args = ap.parse_args()
    key = 'longest loss' if args.losses else 'longest win'
    best = {}
    for f in sorted((Path(args.store) / 'log' / 'gen').glob('*.stats')):
        n = int(f.stem.split('-')[0])
        rows = [r.split('\t') for r in f.read_text().splitlines() if f'\t{key}\t' in r]
        for tm in ('wtm', 'btm'):
            for side, _, plies, fen in (r for r in rows if r[0] == tm):
                if n not in best or int(plies) > best[n][0]:
                    best[n] = (int(plies), fen)
    for n in sorted(best):
        print(n, ('L' if args.losses else 'W') + str(best[n][0]), best[n][1])


if __name__ == '__main__':
    main()
