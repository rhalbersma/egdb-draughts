import os
exec(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'lib.py')).read())
rule=lambda k: edge(k[1])>=1 or (k[1] in LD and not set(k[0])&LD)
S=[k for k in QUIET if rule(k)]
G=core(S)
off=[k for k in S if k[1] not in LD]
print('off-line in rule', len(off), 'kept', sum(k in G for k in off))
tab=collections.defaultdict(lambda:[0,0])
for k in off:
    key=(len(set(k[0])&LD), edge(k[1]), white_can_capture(*k), min(safe_moves(k),4))
    tab[key][k in G]+=1
for key in sorted(tab): 
    d,kp=tab[key]; print(key, 'dropped', d, 'kept', kp)
