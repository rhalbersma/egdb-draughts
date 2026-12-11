#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

"""Random 6x6 positions with 2 to 7 pieces (at least one a side), no man on its promotion row, one FEN per line,
sorted: the positions of pr_check.sh (1500, seed 1).

    python3 fens.py <n> <seed>
"""
import random, sys
rnd = random.Random(int(sys.argv[2]))
out = set()
while len(out) < int(sys.argv[1]):
    n = rnd.randint(2, 7); nw = rnd.randint(1, n - 1); sq = rnd.sample(range(1, 19), n)
    W, B = [], []
    for i, s in enumerate(sq):
        white = i < nw; king = rnd.random() < 0.35
        if not king and ((white and s <= 3) or (not white and s >= 16)): king = True
        (W if white else B).append(('K' if king else '') + str(s))
    out.add(f"{rnd.choice('WB')}:W{','.join(W)}:B{','.join(B)}")
print('\n'.join(sorted(out)))
