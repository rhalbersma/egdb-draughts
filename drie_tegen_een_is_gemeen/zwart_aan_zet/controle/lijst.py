import sys, collections
db, out = sys.argv[1], sys.argv[2]
def rc(n): r=(n-1)//5; return r, 2*((n-1)%5)+(1 if r%2==0 else 0)
NUM = {rc(n): n for n in range(1,51)}
LD = {n for n in range(1,51) if sum(rc(n))==9}
SYM = [lambda r,c:(r,c), lambda r,c:(9-r,9-c), lambda r,c:(9-c,9-r), lambda r,c:(c,r)]
def canon(w,b): return min((tuple(sorted(NUM[f(*rc(x))] for x in w)), NUM[f(*rc(b))]) for f in SYM)
def reach(b, occ):   # quiet king moves
    r,c = rc(b); res=[]
    for dr,dc in ((1,1),(1,-1),(-1,1),(-1,-1)):
        rr,cc=r+dr,c+dc
        while 0<=rr<10 and 0<=cc<10 and NUM[(rr,cc)] not in occ: res.append(NUM[(rr,cc)]); rr+=dr; cc+=dc
    return res
def isloss(v): return v.startswith('-')
rows=[]
for line in open(db):
    if line[0]=='#': continue
    w,b,dw,dbv,cw,cb=line.rstrip('\n').split('\t')
    rows.append((tuple(map(int,w.split(','))),int(b),dw,dbv,cw=='1',cb=='1'))
def group(w,b,dbv,cw,cb):
    if dbv=='-0': return 0
    if cb: return 1
    if cw: return 2
    if b in LD: return 3
    return 4 if any(x in LD for x in reach(b,set(w))) else 5
seen={}; total=collections.Counter(); raw=collections.Counter()
for w,b,dw,dbv,cw,cb in rows:
    if not isloss(dbv): continue
    g=group(w,b,dbv,cw,cb); raw[g]+=1
    k=canon(w,b)
    if k not in seen: seen[k]=(g,int(dbv))
cls=collections.Counter(g for g,_ in seen.values())
# invariant check: btm, black on LD, no white on LD
inv=[r for r in rows if r[1] in LD and not any(x in LD for x in r[0])]
print('invariant set', len(inv), 'lost', sum(isloss(r[3]) for r in inv), 'lost quiet', sum(isloss(r[3]) and not r[5] for r in inv))
print('raw', sorted(raw.items()), 'classes', sorted(cls.items()), 'total', sum(raw.values()), len(seen))
TITLE = {0:'Zwart kan niet zetten (zwarte dam ingesloten)',1:'Zwart moet slaan, en verliest daarna',2:'Zwarte dam staat aangevallen en kan niet ontsnappen',
 3:'Rustig: zwarte dam op de grote lijn, maar wit staat er ook op',4:'Rustig: zwarte dam buiten de grote lijn, kan hem bereiken maar verliest toch',
 5:'Rustig: zwarte dam buiten de grote lijn en kan hem niet bereiken'}
hist=collections.defaultdict(collections.Counter)
for g,d in seen.values(): hist[g][-d]+=1
with open(out,'w') as f:
    f.write('# 3 witte dammen tegen 1 zwarte dam, 10x10, zwart aan zet: alle verloren standen\n')
    f.write('# Een stand per symmetrieklasse (draaiing en spiegeling over de diagonalen). Per stand: witte dammen, zwarte dam,\n')
    f.write('# aantal ply tot wit wint (de zwarte zetten meegeteld; wit doet ply/2 zetten), en de FEN.\n')
    for g in sorted(TITLE):
        items=sorted(((-d,k) for k,(gg,d) in seen.items() if gg==g), key=lambda t:(-t[0],t[1]))
        f.write(f'\n## Groep {g}: {TITLE[g]} ({len(items)} standen; {raw[g]} zonder symmetrie)\n')
        f.write('#  ply: ' + ', '.join(f'{p}: {n}' for p,n in sorted(hist[g].items(),reverse=True)) + '\n')
        for p,(w,b) in items:
            f.write(f'W {w[0]:>2},{w[1]:>2},{w[2]:>2}  Z {b:>2}  {p:>2} ply   B:WK{",K".join(map(str,w))}:BK{b}\n')
