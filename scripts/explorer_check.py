#!/usr/bin/env python3
#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

"""The check of the explorer (explorer/egdb.js) against tbgen: random positions (every number of pieces, then the large
materials, mostly men), their values and those of all their moves by `tbprobe`, written to explorer/check.json;
explorer/check.html (served by scripts/serve_explorer.py) compares the explorer's values with them.

    python3 scripts/explorer_check.py build/international-6x6-tbprobe ~/projects/solving_6x6/build/international-6x6 [n]
"""

import json
import random
import subprocess
import sys
from pathlib import Path


def positions(n, seed):
    rnd = random.Random(seed)
    out = []
    while len(out) < n:
        large = len(out) >= n // 2
        k = rnd.randint(9, 12) if large else rnd.randint(2, 12)
        wp = rnd.randint(max(1, k - 6), min(6, k - 1))
        bp = k - wp
        if not 1 <= bp <= 6:
            continue
        sq = rnd.sample(range(1, 19), k)
        p = .1 if large else .25
        w = [('K' if rnd.random() < p or s <= 3 else '') + str(s) for s in sq[:wp]]           # no man on its promotion row
        b = [('K' if rnd.random() < p or s >= 16 else '') + str(s) for s in sq[wp:]]
        out.append(f"{rnd.choice('WB')}:W{','.join(w)}:B{','.join(b)}")
    return out


def main():
    engine, store = sys.argv[1], sys.argv[2]
    command = [engine] + (['probe'] if engine.endswith('-tbgen') else []) + [store]   # a tbprobe, or a tbgen's probe
    n = int(sys.argv[3]) if len(sys.argv) > 3 else 700
    fens = positions(n, 36)
    cases = []
    for i in range(0, len(fens), 100):
        r = subprocess.run([*command, *fens[i:i + 100]], capture_output=True, text=True, check=True)
        for line in r.stdout.splitlines():
            if not line.startswith('  '):
                fen, dtm, _ = line.split('\t')
                cases.append({'fen': fen, 'value': dtm[len('dtm '):], 'moves': {}})
            else:
                nxt, v = line.strip().split('\t')
                cases[-1]['moves'][nxt] = v.replace(' (for the side to move)', '')
    out = Path(__file__).resolve().parent.parent / 'explorer' / 'check.json'
    out.write_text(json.dumps(cases))
    print(f'{len(cases)} positions, {sum(len(c["moves"]) for c in cases)} moves: {out}')


if __name__ == '__main__':
    main()
