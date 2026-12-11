import os
import sys, collections
_a=sys.argv; sys.argv=['x',os.environ.get('DB31', 'db_3_1.txt'),'any','/dev/null']
exec(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'closure.py')).read().split("print(f'S0")[0])
sys.argv=_a
def edge(n): r,c=rc(n); return min(r,c,9-r,9-c)
QUIET=[k for k in val if not cap[k]]
def wmoves(p):
    w,b=p; occ=set(w)|{b}
    for i,x in enumerate(w):
        for t in quiet(x,occ): yield (tuple(sorted(w[:i]+(t,)+w[i+1:])),b)
def core(S, bm=None):
    S=set(S); bm=bm or black_moves
    while True:
        good={}
        def ok(p):
            if p in good: return good[p]
            res = not white_can_capture(*p) and all(q in S or q in C for q in wmoves(p))
            good[p]=res; return res
        drop={s for s in S if not any(ok(p) for p in bm(s))}
        if not drop: return S
        S-=drop
def safe_moves(k):
    return sum(1 for p in black_moves(k) if not white_can_capture(*p))
