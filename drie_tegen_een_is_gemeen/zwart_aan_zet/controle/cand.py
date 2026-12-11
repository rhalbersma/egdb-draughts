import os
import sys, collections
sys.argv=['x',os.environ.get('DB31', 'db_3_1.txt'),'any','/dev/null']
src=open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'closure.py')).read().split("print(f'S0")[0]
exec(src)
def edge(n): r,c=rc(n); return min(r,c,9-r,9-c)
cands = {
 'S0: black on the line, line free of white': lambda k: k[1] in LD and not set(k[0])&LD,
 'E1: black king not on the edge': lambda k: edge(k[1])>=1,
 'E1 or S0': lambda k: edge(k[1])>=1 or (k[1] in LD and not set(k[0])&LD),
 'E2: black king 2+ squares from the edge': lambda k: edge(k[1])>=2,
 'E2 or S0': lambda k: edge(k[1])>=2 or (k[1] in LD and not set(k[0])&LD),
}
for name,rule in cands.items():
    S={k for k in val if not cap[k] and rule(k)}
    n0=len(S); lost0=sum(val[k].startswith('-') for k in S)
    while True:
        good={}
        def ok(p):
            if p in good: return good[p]
            w,b=p; res=not white_can_capture(w,b)
            if res:
                occ=set(w)|{b}
                for i,x in enumerate(w):
                    for t in quiet(x,occ):
                        q=(tuple(sorted(w[:i]+(t,)+w[i+1:])),b)
                        if q not in S and q not in C: res=False; break
                    if not res: break
            good[p]=res; return res
        drop={s for s in S if not any(ok(p) for p in black_moves(s))}
        if not drop: break
        S-=drop
    print(f'{name}: rule {n0} (lost {lost0}); closed part {len(S)}; black on the line there {sum(k[1] in LD for k in S)}', flush=True)
