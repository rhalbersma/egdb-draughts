#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

"""`tbgen probe` / `tbprobe` output (stdin) as "FEN value" and "  next-FEN value" lines (values D, Wn, Ln), to compare
the values of two builds.
"""
import re, sys
def v(s):
    s = s.replace('dtm ', '').strip()
    if s.startswith('draw'): return 'D'
    m = re.match(r'(win|loss) in (\d+) pl', s)
    return ('W' if m.group(1) == 'win' else 'L') + m.group(2) if m else '?' + s
for line in sys.stdin:
    if not line.strip(): continue
    p = line.rstrip('\n').split('\t')
    print(('  ' if line.startswith(' ') else '') + p[0].strip() + ' ' + v(p[1]))
