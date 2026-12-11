import os
import sys, collections, pickle
sys.argv=['x',os.environ.get('DB31', 'db_3_1.txt'),'any','/dev/null']
src=open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'closure.py')).read().split("print(f'S0")[0]
exec(src)
D = {k for k in val if not cap[k] and val[k]=='D'}
A = set(S0); it=0
def safe(p, T):
    w,b=p
    if white_can_capture(w,b): return False
    occ=set(w)|{b}
    for i,x in enumerate(w):
        for t in quiet(x,occ):
            q=(tuple(sorted(w[:i]+(t,)+w[i+1:])),b)
            if q not in T and q not in C: return False
    return True
dist={k:0 for k in A}
while True:
    it+=1
    new={s for s in D-A if any(safe(p,A) for p in black_moves(s))}
    if not new: break
    A|=new
    for s in new: dist[s]=it
    print(f'round {it}: +{len(new)} -> {len(A)}', flush=True)
R = D-A
print('drawn quiet', len(D), 'reach the line', len(A), 'never', len(R))
pickle.dump((A,R,dist), open('attr.pkl','wb'))
