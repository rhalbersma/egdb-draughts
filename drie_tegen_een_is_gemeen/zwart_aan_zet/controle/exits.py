import os
import sys, collections
sys.argv=['x',os.environ.get('DB31', 'db_3_1.txt'),'line','/dev/null']
src=open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'closure.py')).read().split("print(f'S0")[0]
exec(src)
S=S0
def good(p):
    w,b=p
    if white_can_capture(w,b): return None
    occ=set(w)|{b}; ex=set()
    for i,x in enumerate(w):
        for t in quiet(x,occ):
            q=(tuple(sorted(w[:i]+(t,)+w[i+1:])),b)
            if q in S: continue
            if q in C: ex.add(q); continue
            return None
    return ex
ngood=collections.Counter(); exits_first=set(); exits_all=set(); offers=0
for s in S0:
    gs=[g for g in (good(p) for p in black_moves(s)) if g is not None]
    ngood[min(len(gs),3)]+=1
    best=min(gs,key=len); exits_first|=best
    for g in gs: exits_all|=g
print('good line moves per position (3 = 3 or more):', sorted(ngood.items()))
print('exit positions (black must capture) with the fewest-exit move:', len(exits_first), ' over all good moves:', len(exits_all))
print('values of those exits:', collections.Counter(val[q] for q in exits_first))
# does an exit capture take one white king or more? count white kings on the long diagonal in exits
print('white kings on the long line in exits:', collections.Counter(len(set(q[0])&LD) for q in exits_first))
