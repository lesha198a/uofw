#!/usr/bin/env python3
"""modprep <fwmodule> [kd/<dir>]: Stage 0 of the module pipeline (no model needed). Run fwmod first (done here if
the work dir is missing).

1. Real function boundaries. prxtool and Ghidra only start functions at exports and jal targets, so handlers reached
   through pointers (sysevent/interrupt handlers, callbacks, tail-called statics) get merged into the function before
   them. Candidates: R_MIPS_32 data relocations into code, lui/addiu(ori) pairs carrying HI16/LO16 relocations into
   code, j targets outside the current function, and prologues right after a jr $ra/j. A candidate becomes a start
   when the instruction 8 bytes before it is jr $ra or j (it follows a function end) and no branch of the enclosing
   function targets it (else it is a jump-table label).
   The new starts are written into <m>.dis as '; Subroutine sub_XXXXXXXX' markers (original kept as <m>.dis.orig), so
   fwfunc/modbrief/fwcmp see them. Ghidra's C for those lives inside the previous function: read their asm.
2. ~/dev/psp-fw/work/<m>/manifest.json (machine-readable, for plancheck/gate) and manifest.md (what the planner reads,
   together with brief.md): every function (addr, size, export/library/user-callable, calls, callers, who takes its
   address, strings, error codes with names, ghidra status), pointer tables in data (jump tables, handler structs),
   globals, and the source already in kd/<dir>.
"""
import json
import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import reidx  # noqa: E402
from prxrel import prx_relocs  # noqa: E402
import stublibs  # noqa: E402

INSN = re.compile(r'^\t0x([0-9A-F]{8}): 0x([0-9A-F]{8}) .{6} - (\S+)\s*(.*)')
LABEL = re.compile(r'^(\w+):\s*;\s*Refs:\s*(.*)')
SECT = re.compile(r'^; ==== Section (\S+) - Address 0x([0-9A-F]+) Size 0x([0-9A-F]+) Flags 0x([0-9A-F]+)')
SUB = re.compile(r'^; Subroutine (\S+) - Address 0x([0-9A-F]{8})')
JR_RA = 0x03E00008


def sext(v):
    return v - 0x10000 if v & 0x8000 else v


def read_dis(path):
    insns, labels, starts, sects, mnem = {}, {}, {}, [], {}
    for line in open(path, errors='replace'):
        m = SECT.match(line)
        if m:
            sects.append((m.group(1), int(m.group(2), 16), int(m.group(3), 16), int(m.group(4), 16)))
            continue
        m = SUB.match(line)
        if m:
            starts[int(m.group(2), 16)] = m.group(1)
            continue
        m = INSN.match(line)
        if m:
            insns[int(m.group(1), 16)] = int(m.group(2), 16)
            mnem[int(m.group(1), 16)] = m.group(3)
            continue
        m = LABEL.match(line)
        if m:
            labels[m.group(1)] = [int(x, 16) for x in re.findall(r'0x([0-9A-F]{8})', m.group(2))]
    return insns, labels, starts, sects, mnem


MODATTR = [(0x6000, None), (0x4000, 'SCE_MODULE_KIRK_SEMAPHORE_LIB'), (0x2000, 'SCE_MODULE_KIRK_MEMLMD_LIB')]
PRIV = {0x0000: None, 0x0200: 'SCE_MODULE_MS', 0x0400: 'SCE_MODULE_USB_WLAN', 0x0600: 'SCE_MODULE_APP',
        0x0800: 'SCE_MODULE_VSH', 0x1000: 'SCE_MODULE_KERNEL'}
LOW = [(0x1, 'SCE_MODULE_ATTR_CANT_STOP'), (0x2, 'SCE_MODULE_ATTR_EXCLUSIVE_LOAD'),
       (0x4, 'SCE_MODULE_ATTR_EXCLUSIVE_START')]


def modinfo_line(info):
    """SCE_MODULE_INFO(...) of the original, attr spelled with include/common/module.h's names"""
    a = int(info.get('attrib', '0'), 16)
    names = [n for bit, n in MODATTR[1:] if a & bit]
    if PRIV.get(a & 0x1E00):
        names.append(PRIV[a & 0x1E00])
    names += [n for bit, n in LOW if a & bit]
    rest = a & ~0x7E07
    if rest:
        names.append('0x%04X' % rest)
    major, _, minor = info.get('version', '0.0').partition('.')
    return 'SCE_MODULE_INFO("%s", %s, %d, %d);  (attr 0x%04X)' % (info.get('name'), ' | '.join(names) or '0',
                                                                 int(major), int(minor or 0), a)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    m = sys.argv[1]
    srcdir = sys.argv[2] if len(sys.argv) > 2 else None
    if srcdir and not srcdir.startswith('/'):
        srcdir = os.path.join(reidx.ROOT, srcdir if srcdir.startswith('src/') else 'src/' + srcdir)
    S = os.path.dirname(os.path.abspath(__file__))
    W = '%s/%s' % (reidx.WORK, m)
    prx, fwdir = reidx.find_prx(m)
    if not prx:
        sys.exit('modprep: no PRX for ' + m)
    if not os.path.exists('%s/%s.dis' % (W, m)):
        subprocess.run([S + '/fwmod', m] + (['vsh/module'] if 'vsh' in fwdir else []), check=True)
    dis = '%s/%s.dis' % (W, m)
    if not os.path.exists(dis + '.orig'):
        shutil.copy(dis, dis + '.orig')
    insns, labels, starts0, sects, mnem = read_dis(dis + '.orig')
    code = [(n, a, a + s) for n, a, s, f in sects if f & 4 and 'Stub' not in n]
    stubsect = [(a, a + s) for n, a, s, f in sects if f & 4 and 'Stub' in n]

    def in_code(x):
        return any(a <= x < e for n, a, e in code)

    def in_stub(x):
        return any(a <= x < e for a, e in stubsect)

    data, segs = reidx.segments(prx)
    rel = prx_relocs(data)

    def word_at(addr):
        for vaddr, off, filesz, memsz in segs:
            if vaddr <= addr < vaddr + filesz:
                return int.from_bytes(data[off + addr - vaddr: off + addr - vaddr + 4], 'little')
        return None

    # ---- candidates: (target, why, where)
    cands = {}
    rejected_jt = {}
    def cand(t, why, where):
        if in_code(t) and t % 4 == 0 and t not in starts0:
            cands.setdefault(t, []).append((why, where))
    ptrs_to = {}  # target -> [(kind, where)] for every code address taken (also existing starts)
    for a, t in sorted(rel.items()):
        if t == 2 and not in_code(a):
            w = word_at(a)
            if w is not None and in_code(w):
                cand(w, 'data ptr', a)
                ptrs_to.setdefault(w, []).append(('data', a))
    order = sorted(insns)
    lui = {}
    jtables = set()
    for a in order:
        w = insns[a]
        op, rs, rt = w >> 26, (w >> 21) & 31, (w >> 16) & 31
        if a in starts0:
            lui = {}
        if op == 0x0F and rel.get(a) == 5:
            lui[rt] = (w & 0xFFFF) << 16
        elif rel.get(a) == 6 and rs in lui:
            t = (lui[rs] + (w & 0xFFFF if op == 0x0D else sext(w & 0xFFFF))) & 0xFFFFFFFF
            if in_code(t) and op in (0x09, 0x0D):
                cand(t, 'la', a)
                ptrs_to.setdefault(t, []).append(('code', a))
            elif not in_code(t):
                for k in range(1, 9):
                    x = insns.get(a + 4 * k)
                    if x is not None and x & 0xFC1FFFFF == 0x00000008 and (x >> 21) & 31 != 31:
                        jtables.add(t)
                        break
        elif op == 2:
            cand((a & 0xF0000000) | ((w & 0x3FFFFFF) << 2), 'j', a)
        if a - 8 in insns and (insns[a - 8] == JR_RA or insns[a - 8] >> 26 == 2) \
                and (w >> 16) == 0x27BD and w & 0x8000:
            cand(a, 'prologue', a)

    jlabels = set()
    for t0 in jtables:
        a = t0
        while rel.get(a) == 2:
            w = word_at(a)
            if w is None or not in_code(w):
                break
            jlabels.add(w)
            a += 4
    for t in list(cands):
        if t in jlabels and all(w in ('data ptr', 'prologue') for w, _ in cands[t]):
            rejected_jt[t] = True
    # enclosing original function of an address
    s0 = sorted(starts0)
    def enclosing(x, starts):
        best = None
        for s in starts:
            if s <= x:
                best = s
            else:
                break
        return best
    branch_refs = {}
    for name, refs in labels.items():
        mm = re.match(r'loc_([0-9A-F]{8})$', name)
        if mm:
            branch_refs[int(mm.group(1), 16)] = refs
    def undecodable(t, n=8):
        return sum(1 for k in range(n) if mnem.get(t + 4 * k) == 'Unknown')
    new, rejected, datainc = {}, {}, {}
    for t, whys in sorted(cands.items()):
        if t in rejected_jt:
            rejected[t] = (sorted(set(w for w, _ in whys)), enclosing(t, s0), 'switch case (jump table)')
            continue
        if undecodable(t):
            e = t
            while e in insns and undecodable(e, 4):
                e += 4
            datainc[t] = (e, enclosing(t, s0))
            continue
        prev = insns.get(t - 8)
        after_end = prev is not None and (prev == JR_RA or prev >> 26 == 2)
        enc = enclosing(t, s0)
        inner = [r for r in branch_refs.get(t, []) if enc is not None and enc <= r < t]
        kinds = sorted(set(w for w, _ in whys))
        if after_end and not inner:
            new[t] = kinds
        else:
            rejected[t] = (kinds, enc, 'not after a function end' if not after_end else 'branch target inside 0x%X' % enc)
    for n, a, e in code:  # prxtool gives no label to the function at a section start (usually 0x0)
        if a not in starts0 and a in insns:
            new[a] = ['section start']
            rejected.pop(a, None)
    starts = dict(starts0)
    for t in new:
        starts[t] = 'sub_%08X' % t

    # ---- rewrite the .dis with the new markers
    out = []
    for line in open(dis + '.orig', errors='replace'):
        mm = INSN.match(line)
        if mm and int(mm.group(1), 16) in new:
            t = int(mm.group(1), 16)
            if out and LABEL.match(out[-1]):
                lab = out.pop()
            else:
                lab = None
            out.append('\n; ======================================================\n')
            out.append('; Subroutine sub_%08X - Address 0x%08X \n' % (t, t))
            out.append('; (start found by modprep: %s)\n' % ', '.join(new[t]))
            out.append(lab if lab else 'sub_%08X:\n' % t)
        out.append(line)
    open(dis, 'w').write(''.join(out))

    # ---- functions
    ie = reidx.parse_impexp('%s/%s.impexp' % (W, m))
    funcs = reidx.parse_dis(dis)
    gh = reidx.ghidra_funcs('%s/%s.ghidra.c' % (W, m)) if os.path.exists('%s/%s.ghidra.c' % (W, m)) else {}
    idx = reidx.HeaderIndex()
    exported, libinfo = {}, {}
    for lib in ie['exports']:
        attr = lib['flags'] >> 16  # as in the PRX: 0x0009 is not 0x0001 (only import stubs add 0x8 themselves)
        libinfo[lib['name']] = dict(attr='0x%04X' % attr, version='0x%04X' % (lib['flags'] & 0xFFFF),
                                    user=bool(attr & 0x4000), funcs=len(lib['funcs']), vars=len(lib['vars']))
        for nid, addr, name in lib['funcs']:
            exported.setdefault(addr, (name, lib['name'], '0x%08X' % nid))
    srcnames = reidx.src_addresses(srcdir)
    gstarts = sorted(gh)
    callers = {}
    for f in funcs:
        for c in f['calls']:
            callers.setdefault(c, set()).add(f['addr'])
    impnames = {name for l in ie['imports'] for nid, x, name in l['funcs']}
    fl, stubs = [], []
    for f in funcs:
        a = f['addr']
        if not in_code(a):
            continue
        if f['name'] in impnames and f['size'] == 8 and a not in exported:
            stubs.append('0x%X' % a)
            continue
        name = exported[a][0] if a in exported else f['name']
        g = gh.get(a)
        genc = enclosing(a, gstarts)
        errs = {}
        if g:
            for line in g[1]:
                for mm in re.finditer(r'(-?)0x([0-9a-fA-F]{8})\b', line):
                    v = int(mm.group(2), 16)
                    if mm.group(1):
                        v = (-v) & 0xFFFFFFFF
                    if 0x80000000 <= v < 0x90000000:
                        n = idx.errnames(v)
                        errs['0x%08X' % v] = n[0] if n else None
        strs = {}
        for d in f['data']:
            s = reidx.read_cstr(data, segs, d)
            if s:
                strs['0x%X' % d] = s
        e = dict(addr='0x%X' % a, end='0x%X' % (a + f['size']), size=f['size'], name=name,
                 exported=a in exported, lib=exported[a][1] if a in exported else None,
                 nid=exported[a][2] if a in exported else None,
                 user=libinfo[exported[a][1]]['user'] if a in exported else False,
                 calls=sorted(set(f['calls'])),
                 callers=sorted('0x%X' % x for x in set(f['refs']) | callers.get(f['name'], set())),
                 address_taken=['%s@0x%X' % (k, w) for k, w in ptrs_to.get(a, [])],
                 found_by_modprep=new.get(a), strings=strs, errors=errs,
                 ghidra='ok' if g else ('merged into 0x%X: read the asm' % genc if genc is not None else 'missing'),
                 baddata=bool(g and any('halt_baddata' in x for x in g[1])),
                 src=srcnames.get(a))
        fl.append(e)

    # ---- pointer runs in data (jump tables, handler structs, function tables)
    fstarts = sorted(int(f['addr'], 16) for f in fl)
    def classify(w):
        if in_code(w):
            if w in starts:
                return 'func %s' % (exported.get(w, (starts[w],))[0])
            e = enclosing(w, fstarts)
            return 'label in 0x%X' % e if e is not None else 'code 0x%X (before first function)' % w
        s = reidx.read_cstr(data, segs, w)
        return 'str %r' % s if s else 'data 0x%X' % w
    ptr = sorted(a for a, t in rel.items() if t == 2 and not in_code(a) and not in_stub(a))
    runs, cur = [], []
    for a in ptr:
        if cur and a - cur[-1] > 8:
            runs.append(cur)
            cur = []
        cur.append(a)
    if cur:
        runs.append(cur)
    tables = []
    libnames = set(libinfo) | {l['name'] for l in ie['imports']} | {ie['info'].get('name')}
    expaddrs = set(exported)
    for r in runs:
        items = [(a, word_at(a)) for a in r]
        kinds = [classify(w) for a, w in items]
        if all(k.startswith('data') or (k.startswith('str') and k[5:-1] in libnames) or
               (k.startswith('func') and (w in expaddrs or '0x%X' % w in stubs)) for (a, w), k in zip(items, kinds)):
            continue  # export/import/module tables
        jt = all(k.startswith('label in') for k in kinds) and len(set(kinds)) == 1
        tables.append(dict(start='0x%X' % r[0], end='0x%X' % (r[-1] + 4),
                           kind='jump table of ' + kinds[0][9:] if jt else 'pointers',
                           items=[['0x%X' % a, '0x%X' % w, k] for (a, w), k in zip(items, kinds)]))

    libres = stublibs.resolve([dict(name=l['name'], nids=[n for n, _, _ in l['funcs'] + l['vars']])
                               for l in ie['imports']])
    libprobs, libsline = stublibs.check_module(m)
    man = dict(module=m, prx=prx, info=ie['info'], libraries=libinfo,
               code=[dict(section=n, start='0x%X' % a, end='0x%X' % e) for n, a, e in code],
               imports=[dict(lib=l['name'], flags='0x%08X' % l['flags'],
                             stub=r['archive'] if r['archive'] and not r['missing'] else None,
                             stub_missing=['0x%08X' % n for n in sorted(r['missing'])],
                             funcs=[[('0x%08X' % nid), name, idx.declared(name)] for nid, a, name in l['funcs']])
                        for l, r in zip(ie['imports'], libres)],
               libs_line=libsline, libs_problems=libprobs,
               functions=fl, new_starts=sorted('0x%X' % t for t in new),
               rejected_candidates={'0x%X' % t: v for t, v in rejected.items()}, data_pointer_tables=tables,
               import_stubs=stubs,
               data_in_code=[dict(start='0x%X' % t, end='0x%X' % e, inside='0x%X' % enc) for t, (e, enc) in
                             sorted(datainc.items())],
               srcdir=os.path.relpath(srcdir, reidx.ROOT) if srcdir else None,
               src_files={f: sum(1 for _ in open(os.path.join(srcdir, f), errors='replace'))
                          for f in sorted(os.listdir(srcdir)) if re.search(r'\.(c|h|S|exp)$|^Makefile$', f)}
               if srcdir and os.path.isdir(srcdir) else {})
    json.dump(man, open(W + '/manifest.json', 'w'), indent=1)

    # ---- manifest.md
    o = []
    p = o.append
    p('# manifest %s: %d functions in %s; %d starts found by modprep (Ghidra merged these into the previous one)'
      % (m, len(fl), ', '.join('%s 0x%s-0x%s' % (c['section'], c['start'][2:], c['end'][2:]) for c in man['code']),
         len(new)))
    p('Libraries: ' + '; '.join('%s attr %s%s (%d funcs)' % (n, i['attr'], ' USER-CALLABLE (K1 checks)'
                                                             if i['user'] else '', i['funcs'])
                                for n, i in libinfo.items()))
    p('')
    p('## Scaffolding generated from the original (copy as is; plancheck checks these)')
    p('module info: ' + modinfo_line(ie['info']))
    p('exports.exp library lines, in this order (version, attr exactly as here):')
    for lib in ie['exports']:
        p('  PSP_EXPORT_START(%s, 0x%04X, 0x%04X)  %d NIDs: %s' % (
            lib['name'], lib['flags'] & 0xFFFF, lib['flags'] >> 16, len(lib['funcs']) + len(lib['vars']),
            ' '.join('0x%08X' % n for n, _, _ in lib['funcs'] + lib['vars'])))
    p('Makefile: ' + libsline + '   (build.mak already links: %s)' % ' '.join('-l' + x for x in stublibs.default_libs()))
    for x in libprobs:
        p('  STUB MISSING: ' + x)
    p('')
    p('## Functions: ADDR SIZE NAME [lib] flags | calls | callers | strings | errors')
    p('flags: NEW = start found by modprep (asm only), &=address taken (where), BAD = Ghidra baddata, src=name in source')
    for e in fl:
        fls = []
        if e['found_by_modprep']:
            fls.append('NEW')
        if e['address_taken']:
            fls.append('&' + ','.join(x.split('@')[1] for x in e['address_taken'][:3]))
        if e['baddata']:
            fls.append('BAD')
        if e['src'] and e['src'] != e['name']:
            fls.append('src=' + e['src'])
        p('%6s %5d %s%s %s | %s | %s | %s | %s' % (
            e['addr'][2:], e['size'], e['name'], ' [%s%s]' % (e['lib'], ' U' if e['user'] else '') if e['lib'] else '',
            ' '.join(fls), ', '.join(e['calls']) or '-', ','.join(x[2:] for x in e['callers'][:6]) or '-',
            '; '.join('%r' % s for s in list(e['strings'].values())[:3]) or '-',
            ', '.join('%s%s' % (v, '=' + n if n else '(no name)') for v, n in e['errors'].items()) or '-'))
    p('')
    p('## Pointers stored in data (dump the bytes with fwdata; a word 0 with a relocation = pointer to 0x0)')
    for t in tables:
        if t['kind'].startswith('jump'):
            p('%s-%s %s (%d entries)' % (t['start'][2:], t['end'][2:], t['kind'], len(t['items'])))
        else:
            p('%s-%s: ' % (t['start'][2:], t['end'][2:]) + '; '.join('%s->%s' % (a[2:], k) for a, w, k in t['items']))
    if datainc:
        p('')
        p('## DATA INSIDE CODE (not instructions; emitted by the original with inline asm or a const in .text): ' +
          ', '.join('%X-%X in function %X' % (t, e, enc) for t, (e, enc) in sorted(datainc.items())))
    p('')
    p('Import stubs (not to write): %d at %s-%s' % (len(stubs), stubs[0][2:] if stubs else '-',
                                                   stubs[-1][2:] if stubs else '-'))
    if rejected:
        p('')
        p('## Code addresses taken that are NOT function starts (labels): ' + ', '.join(
            '%X(%s)' % (t, v[2]) for t, v in sorted(rejected.items())[:40]))
    if man['src_files']:
        p('')
        p('## Existing source %s: %s' % (man['srcdir'], ', '.join('%s(%d)' % kv for kv in man['src_files'].items())))
    txt = '\n'.join(o) + '\n'
    open(W + '/manifest.md', 'w').write(txt)
    # brief.md with the new boundaries
    subprocess.run([S + '/modbrief', m] + ([os.path.relpath(srcdir, reidx.ROOT)] if srcdir else []),
                   stdout=subprocess.DEVNULL, check=False)
    print('%s/manifest.md (%d lines), manifest.json, brief.md; %d new function starts: %s' % (
        W, len(o), len(new), ' '.join('%X' % t for t in sorted(new)) or '-'))


main()
