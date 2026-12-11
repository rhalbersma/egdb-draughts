import os
import sys, collections
sys.argv=['x',os.environ.get('DB31', 'db_3_1.txt'),'any','/dev/null']
src=open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'closure.py')).read().split("print(f'S0")[0]
exec(src)
def show(title, pred):
    c=collections.Counter(b for k,b in ((k,k[1]) for k in val) if pred(k))
    print(title, sum(c.values()))
    for r in range(10):
        print(' '.join(f'{c[NUM[(r,cc)]]:5d}' if (r,cc) in NUM else '    .' for cc in range(10)))
lostq=lambda k: val[k].startswith('-') and not cap[k]
show('quiet losses (black need not capture), by square of the black king', lostq)
show('quiet losses, black off the line, white on it', lambda k: lostq(k) and k[1] not in LD and set(k[0])&LD)
show('quiet losses, nobody on the line', lambda k: lostq(k) and k[1] not in LD and not set(k[0])&LD)
