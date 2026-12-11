import os
exec(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'lib.py')).read())
ring=lambda n: edge(n)+1
for r in (2,3,4,5):
    S=[k for k in QUIET if ring(k[1])>=r]
    G=core(S)
    print(f'ring >= {r}: {len(S)} positions (draw {sum(val[k]=="D" for k in S)}, lost {sum(val[k].startswith("-") for k in S)}); '
          f'closed core {len(G)}, of which black on the long line {sum(k[1] in LD for k in G)}', flush=True)
