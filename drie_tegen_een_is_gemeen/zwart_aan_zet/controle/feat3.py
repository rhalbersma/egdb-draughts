import os
exec(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'lib.py')).read())
wl=lambda k: len(set(k[0])&LD)
s0=lambda k: k[1] in LD and wl(k)==0
D=[k for k in QUIET if val[k]=='D']
Dset=set(D)
G=core(D)   # sanity: all quiet draws are closed
print('all quiet draws closed:', len(G)==len(D))
def test(name, rule):
    S=[k for k in QUIET if rule(k)]
    lost=sum(val[k].startswith('-') for k in S)
    Gc=core(S)
    off=[k for k in S if wl(k)>0 and k[1] not in LD]
    print(f'{name}: {len(S)} positions (lost {lost}), closed core {len(Gc)}; with white on the line and black off: {len(off)} -> {sum(k in Gc for k in off)}', flush=True)
test('A: everything except black on the line with white on it', lambda k: not (k[1] in LD and wl(k)>0))
test('B: A, and black not on the edge', lambda k: not (k[1] in LD and wl(k)>0) and (edge(k[1])>=1 or s0(k)))
test('C: A, and black not attacked', lambda k: not (k[1] in LD and wl(k)>0) and (not white_can_capture(*k)))
test('D: A, black not on the edge and not attacked', lambda k: not (k[1] in LD and wl(k)>0) and (s0(k) or (edge(k[1])>=1 and not white_can_capture(*k))))
