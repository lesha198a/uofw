#!/usr/bin/env python3
"""Formatter for fwdiff: python3 -I fwdiff.py <dumpdir> <NAME> <orig.dis>. See fwdiff.
FWDIFF_ALL=1: do not collapse equal runs. FWDIFF_SEM=1: also collapse replaced runs that differ only in register
names and branch targets (what is left is reordering, spills, cross-jumping and real differences)."""
import difflib
import os
import re
import sys

d, name, dis = sys.argv[1:4]
oaddr, baddr = (int(x, 16) for x in open(f'{d}/{name}.addr').read().split())

onames = {}
for line in open(dis, errors='replace'):
    m = re.match(r'\s*0x([0-9A-F]{8}): 0x([0-9A-F]{8}) .* - jal\s+(\S+)', line)
    if m:
        onames[(int(m.group(2), 16) & 0x3FFFFFF) << 2] = m.group(3)
    m = re.match(r'; Subroutine (\S+) - Address 0x([0-9A-F]{8})', line)
    if m:
        onames[int(m.group(2), 16)] = m.group(1)
bnames = {}
for line in open(f'{d}/built.syms'):
    a, n = line.split()
    bnames.setdefault(int(a, 16), n)
# Built functions that have an original address are shown under the original's name, so calls compare equal.
for line in open(f'{d}/built2orig'):
    a, oa = (int(x, 16) for x in line.split())
    if oa in onames:
        bnames[a] = onames[oa]
rels = {'o': {}, 'b': {}}
for line in open(f'{d}/{name}.rel'):
    side, off, t = line.split()
    rels[side][int(off, 16)] = int(t)


def load(side, names):
    base = oaddr if side == 'orig' else baddr
    rel = rels[side[0]]
    out = []
    for line in open(f'{d}/{name}.{side}.txt'):
        m = re.match(r'\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(.*)', line)
        if not m:
            continue
        word, ins = int(m.group(2), 16), m.group(3).strip()
        off = int(m.group(1), 16)
        if ins.startswith(('jal\t', 'j\t')):
            t = (word & 0x3FFFFFF) << 2
            if ins.startswith('j\t') and 0 <= t - base < 0x10000 and (t - base) // 4 < 0x4000:
                ins = f'j\t0x{t - base:x}'  # function-relative, like the branches
            else:
                ins = ins.split('\t')[0] + '\t' + names.get(t, f'0x{t:x}')
        elif rel.get(off) == 5:
            ins = re.sub(r',0x[0-9a-f]+$', ',%hi', ins)
        elif rel.get(off) == 6:
            ins = re.sub(r',-?\d+(\(|$)', r',%lo\1', ins)
        ins = re.sub(r'\s+', ' ', ins)
        out.append((off, ins))
    return out


REG = r'\b(zero|at|v[01]|a[0-3]|t[0-9]|s[0-8]|k[01]|gp|fp|ra)\b'  # sp kept: stack slots


def blind(ins):
    """Registers -> R, branch/jump targets -> T: two instructions that differ only in these are a register
    renaming (or a moved block) when their whole hunk does."""
    return re.sub(r'0x[0-9a-f]+$', 'T', re.sub(REG, 'R', ins)) if ins.split(' ')[0][0] in 'bj' else re.sub(REG, 'R', ins)


o, b = load('orig', onames), load('built', bnames)
SEM = os.environ.get('FWDIFF_SEM')
print(f'==== {name}: orig @0x{oaddr:X} ({len(o)} ins)  built @0x{baddr:X} ({len(b)} ins)')
sm = difflib.SequenceMatcher(None, [x[1] for x in o], [x[1] for x in b], autojunk=False)
for tag, i1, i2, j1, j2 in sm.get_opcodes():
    if SEM and tag == 'replace' and i2 - i1 == j2 - j1 and \
            all(blind(o[i1 + k][1]) == blind(b[j1 + k][1]) for k in range(i2 - i1)):
        print(f'      ... {i2 - i1} differ in registers/targets only')
        continue
    for k in range(max(i2 - i1, j2 - j1)):
        l = f'{o[i1 + k][0]:04x} {o[i1 + k][1]}' if i1 + k < i2 else ''
        r = f'{b[j1 + k][0]:04x} {b[j1 + k][1]}' if j1 + k < j2 else ''
        mark = ' ' if tag == 'equal' else {'replace': '|', 'delete': '<', 'insert': '>'}[tag]
        if tag == 'equal' and not os.environ.get('FWDIFF_ALL') and k not in (0, i2 - i1 - 1) and i2 - i1 > 6:
            if k == 1:
                print(f'      ... {i2 - i1 - 2} equal')
            continue
        print(f'{l:44s} {mark} {r}')

# Register-blind summary: instructions with registers -> R, branch targets dropped (%hi/%lo already symbolic); what is
# left over on one side only is usually the semantic part of a mismatch (or a moved/merged instruction).


def canon(ins):
    op = ins.split(' ')[0]
    if op.startswith('b') and op not in ('break',):
        return op
    if op in ('j',):
        return 'j'
    if op == 'nop':
        return None
    s = re.sub(REG, 'R', ins)
    return s


from collections import Counter
co = Counter(filter(None, (canon(x[1]) for x in o)))
cb = Counter(filter(None, (canon(x[1]) for x in b)))
only_o, only_b = co - cb, cb - co
if only_o or only_b:
    print('  register-blind, only in orig :', ', '.join(f'{k} x{v}' if v > 1 else k for k, v in sorted(only_o.items())))
    print('  register-blind, only in built:', ', '.join(f'{k} x{v}' if v > 1 else k for k, v in sorted(only_b.items())))
else:
    print('  register-blind: same instruction multiset (ignoring nops)')

# Stack-slot map: align again with stack offsets blinded too, then pair the $sp offsets of matched instructions.
# A consistent 1:1 map means the frame layout differs only by a renumbering of the slots; a slot that maps to
# several is where a value lives in different slots on the two sides (check those by hand).
SP = re.compile(r'(-?\d+)\(sp\)$|,sp,(-?\d+)$')


def spblind(ins):
    return SP.sub('S', blind(ins))


def spoff(ins):
    m = SP.search(ins)
    return None if not m else int(m.group(1) or m.group(2))


sm2 = difflib.SequenceMatcher(None, [spblind(x[1]) for x in o], [spblind(x[1]) for x in b], autojunk=False)


def saveslots(code):
    """Slots of the callee-saved registers ($s*, $fp, $ra): stored in the prologue, not compared."""
    return {spoff(x[1]) for x in code[:24] if re.match(r'sw (s[0-8]|fp|ra),\d+\(sp\)$', x[1])}


so_save, sb_save = saveslots(o), saveslots(b)
pairs = Counter()
for tag, i1, i2, j1, j2 in sm2.get_opcodes():
    if tag == 'equal':
        for k in range(i2 - i1):
            so, sb = spoff(o[i1 + k][1]), spoff(b[j1 + k][1])
            if so is None or o[i1 + k][1].startswith('addiu sp,sp') or so in so_save or sb in sb_save:
                continue
            pairs[(so, sb)] += 1
fwd, rev = {}, {}
for (so, sb), n in pairs.items():
    fwd.setdefault(so, {})[sb] = n
    rev.setdefault(sb, {})[so] = n
moved = sorted(f'{so}->{sb}' for (so, sb) in pairs if so != sb and len(fwd[so]) == 1 and len(rev[sb]) == 1)
bad = [f'orig {so} -> built ' + ' '.join(f'{sb}(x{n})' for sb, n in sorted(v.items()))
       for so, v in sorted(fwd.items()) if len(v) > 1] + \
      [f'built {sb} <- orig ' + ' '.join(f'{so}(x{n})' for so, n in sorted(v.items()))
       for sb, v in sorted(rev.items()) if len(v) > 1]
if moved or bad:
    print('  stack slots renumbered 1:1 (orig->built):', ', '.join(moved) or 'none')
    if bad:
        print('  stack slots not 1:1 (or misaligned):', '; '.join(bad))
