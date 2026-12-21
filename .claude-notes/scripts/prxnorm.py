#!/usr/bin/env python3
"""prxnorm.py MODE < prxtool -f output. MODE=sets: module info + exports/imports as sorted sets (library and NID
order dropped, import flags dropped, GP dropped). MODE=order: one line per library + its NIDs in file order."""
import re, sys
mode = sys.argv[1]
hdr, blocks, cur = [], [], None
for l in sys.stdin.read().splitlines():
    l = re.sub(r' \[0x[0-9A-Fa-f]+\]', '', l).rstrip()
    m = re.match(r'(Export|Import) \d+, (Name \S+, Functions \d+, Variables \d+)(, flags ([0-9A-Fa-f]+))?$', l)
    if m:
        h = f'{m[1]} {m[2]}' + (f', flags {m[4]}' if m[1] == 'Export' and m[4] else '')
        cur = [h, []]; blocks.append(cur); continue
    if re.match(r'(Name|Attrib|Version):', l): hdr.append(l); continue
    if cur and re.match(r'0x[0-9A-F]{8}', l): cur[1].append(l)
if mode == 'sets':
    print('\n'.join(hdr))
    for h, ls in sorted(blocks, key=lambda b: b[0]):
        print(h); print('\n'.join('    ' + x for x in sorted(ls)))
else:
    for h, ls in blocks: print(h.split(',')[0], ' '.join(x.split()[0] for x in ls))
