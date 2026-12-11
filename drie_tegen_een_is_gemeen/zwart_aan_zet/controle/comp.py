import os
import sys, collections, pickle
sys.argv=['x',os.environ.get('DB31', 'db_3_1.txt'),'any','/dev/null']
src=open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'closure.py')).read().split("print(f'S0")[0]
exec(src)
A,R,dist=pickle.load(open('attr.pkl','rb'))
# weakly connected components of R: s -> q when black moves and white replies, both ending in R
par={k:k for k in R}
def find(x):
    while par[x]!=x: par[x]=par[par[x]]; x=par[x]
    return x
for s in R:
    for p in black_moves(s):
        w,b=p; occ=set(w)|{b}
        if white_can_capture(w,b): continue
        for i,x in enumerate(w):
            for t in quiet(x,occ):
                q=(tuple(sorted(w[:i]+(t,)+w[i+1:])),b)
                if q in R:
                    a,c=find(s),find(q)
                    if a!=c: par[a]=c
sizes=collections.Counter(find(k) for k in R)
print('components', len(sizes), 'largest', sorted(sizes.values(),reverse=True)[:8])
# how simple is "white holds the line, black off it"?
Q=[k for k in val if not cap[k] and k[1] not in LD and set(k[0])&LD]
print('black quiet, black off the line, white on the line:', len(Q), ' lost', sum(val[k].startswith('-') for k in Q), ' draw', sum(val[k]=='D' for k in Q))
Q0=[k for k in val if not cap[k] and k[1] not in LD and not set(k[0])&LD]
print('black quiet, nobody on the line:', len(Q0), ' lost', sum(val[k].startswith('-') for k in Q0), ' draw', sum(val[k]=='D' for k in Q0))
