#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

"""An oracle for the sites over a store built by a toolchain: its tbprobe (`<rules>-<board>-tbprobe <store> FEN...`), or
its tbgen (`<rules>-<board>-tbgen probe <store> FEN...`, for a toolchain installed before tbprobe).

analyse(fen) -> (value, [(notation, value for the mover, next fen)]), best first, as the oracles of sitekit. Values are
'D', 'Wn' (win in n plies) or 'Ln' (loss in n plies); the value of a move is for the side making it, the move included.

A probe call costs about two seconds whatever the number of positions (the store is opened each time), so the positions a
page needs are asked in batches: prefetch(fens) for a set of positions, tree(fen, plies) for every position up to a depth,
lines(fens) for the main lines (fastest win, longest defence) from positions to the end of the game. analyse() of a
position not yet asked probes it alone.

The notation comes from the positions: the square the moving piece leaves and the square it ends on, '-' for a move, 'x'
for a capture. Two moves of one position with the same name (two captures from and to the same squares that take different pieces)
raise an error: their notation would need the route.
"""

import re
import subprocess

BATCH = 2000


def _value(s):
    s = s.strip()
    if s.startswith('draw'):
        return 'D'
    m = re.match(r'(win|loss) in (\d+) pl', s)
    if not m:
        raise ValueError(f'unknown value: {s}')
    return ('W' if m.group(1) == 'win' else 'L') + m.group(2)


def rank(v):
    """sort key: the fastest win first, then draws, then the slowest loss"""
    if v == 'D':
        return (1, 0)
    return (0, int(v[1:])) if v[0] == 'W' else (2, -int(v[1:]))


def parse_fen(fen):
    """-> side to move, {square: (colour, king)}"""
    stm, w, b = fen.split(':')
    sq = {}
    for colour, part in (('W', w[1:]), ('B', b[1:])):
        for t in part.split(','):
            if t:
                sq[int(t.lstrip('K'))] = (colour, t.startswith('K'))
    return stm, sq


def notation(fen, nxt):
    stm, a = parse_fen(fen)
    _, b = parse_fen(nxt)
    mine = lambda s: {n for n, (c, _) in s.items() if c == stm}
    theirs = lambda s: {n for n, (c, _) in s.items() if c != stm}
    fr, to = mine(a) - mine(b), mine(b) - mine(a)
    cap = len(theirs(b)) < len(theirs(a))
    if not fr and not to:            # a king that captures round and ends where it started
        moved = [n for n in mine(a) if a[n] != b.get(n)]
        fr = to = set(moved) if moved else set()
    if len(fr) != 1 or len(to) != 1:
        raise ValueError(f'cannot name the move {fen} -> {nxt}')
    return f"{fr.pop()}{'x' if cap else '-'}{to.pop()}"


class TbOracle:
    def __init__(self, tool, store):
        self.tool, self.store = str(tool), str(store)
        self.command = [self.tool] + (['probe'] if self.tool.endswith('-tbgen') else []) + [self.store]
        self.cache = {}
        self.calls = 0

    def prefetch(self, fens):
        need = list(dict.fromkeys(f for f in fens if f not in self.cache))
        for i in range(0, len(need), BATCH):
            self.calls += 1
            out = subprocess.run(self.command + need[i:i + BATCH], capture_output=True, text=True,
                                 check=True).stdout
            cur = None
            for line in out.splitlines():
                if not line.strip():
                    continue
                if not line.startswith(' '):
                    f, v = line.split('\t')[:2]
                    if f.startswith('bad FEN'):
                        raise ValueError(line)
                    cur = f
                    self.cache[f] = (_value(v.replace('dtm ', '')), [])
                else:
                    f, v = line.strip().split('\t')[:2]
                    self.cache[cur][1].append((notation(cur, f), _value(v), f))
            for f in need[i:i + BATCH]:
                if f not in self.cache:
                    raise RuntimeError(f'{self.tool} gave no value for {f}')
                v, legal = self.cache[f]
                names = [m[0] for m in legal]
                if len(set(names)) != len(names):
                    raise ValueError(f'two moves named alike in {f}: {sorted({n for n in names if names.count(n) > 1})}')
                legal.sort(key=lambda m: rank(m[1]))

    def analyse(self, fen):
        if fen not in self.cache:
            self.prefetch([fen])
        return self.cache[fen]

    def tree(self, fen, plies):
        """every position up to plies from fen (the positions at depth plies too: their moves are shown)"""
        level = [fen]
        for _ in range(plies + 1):
            self.prefetch(level)
            level = list(dict.fromkeys(m[2] for f in level for m in self.cache[f][1]))

    def lines(self, fens):
        """the main lines from won or lost positions to the end of the game: each position's best move (legal[0]), in
        lock step (a drawn position has no end: it is asked, not followed)"""
        self.prefetch(fens)
        cur = list(dict.fromkeys(f for f in fens if self.cache[f][0] != 'D'))
        while cur:
            self.prefetch(cur)
            cur = list(dict.fromkeys(self.cache[f][1][0][2] for f in cur if self.cache[f][1]))
