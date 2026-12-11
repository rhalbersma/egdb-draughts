# Greatest closed subset of S0 = {black to move, black king on the long diagonal, no white king on it, black need not capture}.
# s stays in S if black has a move after which white cannot capture and every white move gives a position in S,
# or one in C = {black to move, black must capture, and the database says draw (the capture goes into a drawn 2-1)}.
import sys, collections, time
db, mode = sys.argv[1], sys.argv[2]          # mode: any | line (black only moves along the long diagonal)
def rc(n): r=(n-1)//5; return r, 2*((n-1)%5)+(1 if r%2==0 else 0)
NUM = {rc(n): n for n in range(1,51)}
LD = frozenset(n for n in range(1,51) if sum(rc(n))==9)
RAYS = {}
for n in range(1,51):
    r,c = rc(n); RAYS[n]=[]
    for dr,dc in ((1,1),(1,-1),(-1,1),(-1,-1)):
        ray=[]; rr,cc=r+dr,c+dc
        while 0<=rr<10 and 0<=cc<10: ray.append(NUM[(rr,cc)]); rr+=dr; cc+=dc
        if ray: RAYS[n].append(ray)
val, cap = {}, {}
for line in open(db):
    if line[0]=='#': continue
    w,b,dw,dbv,cw,cb=line.rstrip('\n').split('\t')
    k=(tuple(map(int,w.split(','))),int(b)); val[k]=dbv; cap[k]=cb=='1'
S0 = {k for k in val if not cap[k] and val[k]=='D'} if mode=='alldraw' else {k for k in val if not cap[k] and not val[k].startswith('-')} if mode=='allnotlost' else {k for k in val if k[1] in LD and not (set(k[0]) & LD) and not cap[k]}
C = {k for k in val if cap[k] and not val[k].startswith('-')}
def quiet(sq, occ):
    for ray in RAYS[sq]:
        for t in ray:
            if t in occ: break
            yield t
def white_can_capture(w, b):
    occ=set(w)
    for x in w:
        for ray in RAYS[x]:
            for i,t in enumerate(ray):
                if t==b:
                    if i+1<len(ray) and ray[i+1] not in occ: return True
                    break
                if t in occ: break
    return False
def black_moves(k):
    w,b=k; occ=set(w)
    for t in quiet(b, occ):
        if mode in ('line',) and t not in LD: continue
        yield (w,t)
print(f'S0 {len(S0)}  C {len(C)}  mode {mode}', flush=True)
S=set(S0); it=0
while True:
    it+=1; t0=time.time(); good={}
    def ok(p):
        if p in good: return good[p]
        w,b=p; res=True
        if white_can_capture(w,b): res=False
        else:
            occ=set(w)|{b}
            for i,x in enumerate(w):
                for t in quiet(x, occ):
                    q=(tuple(sorted(w[:i]+(t,)+w[i+1:])),b)
                    if q not in S and q not in C: res=False; break
                if not res: break
        good[p]=res; return res
    drop={s for s in S if not any(ok(p) for p in black_moves(s))}
    S-=drop
    print(f'iteration {it}: removed {len(drop)}, left {len(S)} ({time.time()-t0:.0f} s)', flush=True)
    if not drop: break
out=sys.argv[3]
with open(out,'w') as f:
    for k in sorted(S0-S, key=lambda k:(k[1],k[0])): f.write(f'B:WK{",K".join(map(str,k[0]))}:BK{k[1]}\t{val[k]}\n')
