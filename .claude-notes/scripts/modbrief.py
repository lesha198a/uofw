#!/usr/bin/env python3
"""modbrief <fwmodule> [src/kd/<dir>]: everything to know about a firmware module before writing it, in one page.

Replaces the ~30 grep/sed/prxtool calls each module used to start with: module info and a ready SCE_MODULE_INFO,
per-model variants, exports (vs exports.exp, or a draft of it), imports (stub lib in lib/? prototype in include/?),
a Makefile LIBS line, every function (size, callers, callees, data refs, uOFW name if the source has its address),
strings, globals, and the error codes the decompile uses with their names in include/.
Run fwmod <fwmodule> first. Writes ~/dev/psp-fw/work/<fwmodule>/brief.md and prints it.
"""
import glob
import hashlib
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import reidx  # noqa: E402
import stublibs  # noqa: E402

ATTR_NAMES = [(0x1000, 'SCE_MODULE_KERNEL'), (0x0800, 'SCE_MODULE_VSH'), (0x0600, 'SCE_MODULE_APP'),
              (0x0400, 'SCE_MODULE_USB_WLAN'), (0x0200, 'SCE_MODULE_MS')]
ATTR_BITS = [(0x2000, 'SCE_MODULE_KIRK_MEMLMD_LIB'), (0x4000, 'SCE_MODULE_KIRK_SEMAPHORE_LIB'),
             (0x0001, 'SCE_MODULE_ATTR_CANT_STOP'), (0x0002, 'SCE_MODULE_ATTR_EXCLUSIVE_LOAD'),
             (0x0004, 'SCE_MODULE_ATTR_EXCLUSIVE_START')]


def attr_expr(a):
    parts = []
    lvl = a & 0x1E00
    for v, n in ATTR_NAMES:
        if lvl == v:
            parts.append(n)
            break
    else:
        if lvl:
            parts.append('0x%04X' % lvl)
    rest = a & ~0x1E00
    for v, n in ATTR_BITS:
        if rest & v:
            parts.append(n)
            rest &= ~v
    if rest:
        parts.append('0x%X' % rest)
    return ' | '.join(parts) or 'SCE_MODULE_USER'


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    m = sys.argv[1]
    srcdir = sys.argv[2] if len(sys.argv) > 2 else None
    if srcdir and not srcdir.startswith('/'):
        srcdir = os.path.join(reidx.ROOT, srcdir if srcdir.startswith('src/') else 'src/' + srcdir)
    W = '%s/%s' % (reidx.WORK, m)
    prx, fwdir = reidx.find_prx(m)
    if not prx or not os.path.exists('%s/%s.dis' % (W, m)):
        sys.exit('run fwmod %s first (prx: %s)' % (m, prx))
    ie = reidx.parse_impexp('%s/%s.impexp' % (W, m))
    funcs = reidx.parse_dis('%s/%s.dis' % (W, m))
    gh = reidx.ghidra_funcs('%s/%s.ghidra.c' % (W, m)) if os.path.exists('%s/%s.ghidra.c' % (W, m)) else {}
    idx = reidx.HeaderIndex()
    srcnames = reidx.src_addresses(srcdir)
    data, segs = reidx.segments(prx)
    out = []
    p = out.append

    # ---- module
    info = ie['info']
    attr = int(info.get('attrib', '0'), 16)
    ver = info.get('version', '0.0').split('.')
    sdkaddr = None
    for lib in ie['exports']:
        for nid, addr, name in lib['vars']:
            if name == 'module_sdk_version':
                sdkaddr = addr
    sdk = reidx.read_u32(prx, sdkaddr) if sdkaddr is not None else None
    p('# %s (%s/%s.prx, %d bytes)' % (info.get('name'), fwdir, m, len(data)))
    p('')
    # the whole attr, KIRK bits included: nothing in the build adds them (built PRX checked 2026-12-17)
    p('SCE_MODULE_INFO("%s", %s, %d, %d);' % (info.get('name'), attr_expr(attr), int(ver[0]), int(ver[1])))
    p('SCE_SDK_VERSION(%s);' % ('SDK_VERSION' if sdk == 0x06060010 else ('0x%08X' % sdk if sdk is not None else '?')))
    p('attr 0x%04X, gp 0x%s, segments: %s' % (attr, info.get('gp'), ', '.join(
        'va 0x%X filesz 0x%X memsz 0x%X (file off 0x%X)' % (v, fs, ms, o) for v, o, fs, ms in segs)))
    base = re.sub(r'_\d\dg$', '', m)
    variants = sorted(set(glob.glob('%s/660/F0/%s/%s_*g.prx' % (reidx.FW, fwdir, base)) +
                          glob.glob('%s/660/F0/%s/%s.prx' % (reidx.FW, fwdir, base))))
    if len(variants) > 1:
        h = {v: hashlib.md5(open(v, 'rb').read()).hexdigest()[:8] for v in variants}
        groups = {}
        for v in variants:
            groups.setdefault(h[v], []).append(os.path.basename(v)[:-4])
        p('variants (same md5 grouped): ' + ' | '.join(' '.join(g) for g in groups.values()))
        mine = open(prx, 'rb').read()
        for v in variants:
            if v == prx:
                continue
            o = open(v, 'rb').read()
            nd = sum(1 for a, b in zip(mine, o) if a != b) + abs(len(mine) - len(o))
            p('  %s: %d bytes differ from %s (sizes %d/%d)' % (os.path.basename(v)[:-4], nd, m, len(o), len(mine)))
    p('')

    # ---- exports
    expfile = os.path.join(srcdir, 'exports.exp') if srcdir else None
    exptxt = open(expfile).read() if expfile and os.path.exists(expfile) else None
    p('## Exports' + ('' if exptxt else ' (no exports.exp yet: draft below)'))
    draft = ['PSP_BEGIN_EXPORTS', '']
    for lib in ie['exports']:
        f = lib['flags']
        a, v = f >> 16, f & 0xFFFF  # attr as in the PRX (0x0009 stays 0x0009)
        p('%s flags %08X -> PSP_EXPORT_START(%s, 0x%04X, 0x%04X)' % (lib['name'], f, lib['name'], v, a))
        draft.append('PSP_EXPORT_START(%s, 0x%04X, 0x%04X)' % (lib['name'], v, a))
        for kind in ('funcs', 'vars'):
            for nid, addr, name in lib[kind]:
                own = srcnames.get(addr)
                flag = ''
                if exptxt is not None and ('0x%08X' % nid) not in exptxt.upper().replace('0X', '0x') \
                        and not (lib['name'] == 'syslib' and name in exptxt):
                    flag = '  ** not in exports.exp'
                p('  %08X %08X %s%s%s' % (nid, addr, name, ' (src: %s)' % own if own and own != name else '', flag))
                mac = 'VAR' if kind == 'vars' else 'FUNC'
                if lib['name'] == 'syslib':
                    draft.append('PSP_EXPORT_%s_HASH(%s)' % (mac, name))
                else:
                    draft.append('PSP_EXPORT_%s_NID(%s, 0x%08X)' % (mac, name, nid))
        draft += ['PSP_EXPORT_END', '']
    draft.append('PSP_END_EXPORTS')
    if not exptxt:
        p('```')
        out.extend(draft)
        p('```')
    p('')

    # ---- imports
    p('## Imports (-lX = the lib/*.a that provides every NID; decl = header that has a prototype)')
    res = stublibs.resolve([dict(name=l['name'], nids=[n for n, _, _ in l['funcs'] + l['vars']])
                            for l in ie['imports']])
    for lib, r in zip(ie['imports'], res):
        miss = ' '.join('%08X' % n for n in sorted(r['missing']))
        p('%s flags %08X  %s%s' % (lib['name'], lib['flags'], '-l' + r['archive'][3:-2] if r['archive'] else '',
                                   '  ** NO STUB for %s (mkstubs)' % miss if miss else ''))
        for nid, addr, name in lib['funcs'] + lib['vars']:
            d = idx.declared(name)
            unk = name.endswith('%08X' % nid)
            p('  %08X %s%s%s' % (nid, name, '  [%s]' % d if d else '  ** no prototype',
                                 '  (unknown NID: nidguess)' if unk else ''))
    p('Makefile: ' + stublibs.libs_line(res) + '  (build.mak adds %s)' % ' '.join('-l' + x for x in stublibs.default_libs()))
    p('')

    # ---- functions
    exported = {}
    for lib in ie['exports']:
        for nid, addr, name in lib['funcs']:
            exported.setdefault(addr, name)
    p('## Functions (addr size name | callers | calls | ghidra lines; "src" = name in the uOFW source)')
    tot = 0
    for f in funcs:
        a = f['addr']
        tot += f['size']
        name = exported.get(a) or f['name']
        g = gh.get(a)
        glines = len([x for x in g[1] if x.strip()]) if g else 0
        bad = ' BADDATA' if g and any('halt_baddata' in x for x in g[1]) else ''
        calls = sorted(set(c for c in f['calls']))
        p('%08X %5d %-40s | %2d callers | %s | %d%s%s' % (
            a, f['size'], name, len(f['refs']), ', '.join(calls) if calls else '-', glines, bad,
            ' | src: ' + srcnames[a] if a in srcnames else ''))
    p('%d functions, %d bytes of code; %d already have an Address comment in the source' % (
        len(funcs), tot, sum(1 for f in funcs if f['addr'] in srcnames)))
    p('')

    # ---- data: strings and globals
    refs = {}
    for f in funcs:
        for d in f['data']:
            refs.setdefault(d, set()).add(f['addr'])
    strs = [(d, reidx.read_cstr(data, segs, d)) for d in sorted(refs)]
    p('## Strings referenced by code (addr | #funcs | string)')
    for d, s in strs:
        if s:
            p('  %08X | %d | %r' % (d, len(refs[d]), s))
    other = ['%X' % d + ('(%d)' % len(refs[d]) if len(refs[d]) > 1 else '') for d, s in strs if not s]
    p('## Other data refs (%d; addr(#funcs if >1); dump with fwdata)' % len(other))
    for i in range(0, len(other), 14):
        p('  ' + ' '.join(other[i:i + 14]))
    p('')

    # ---- error codes
    if gh:
        vals = {}
        for a, (gname, lines) in gh.items():
            for line in lines:
                for mm in re.finditer(r'(-?)0x([0-9a-fA-F]{8})\b', line):
                    v = int(mm.group(2), 16)
                    if mm.group(1):
                        v = (-v) & 0xFFFFFFFF
                    if 0x80000000 <= v < 0x90000000:
                        vals.setdefault(v, set()).add(exported.get(a) or gname)
        if vals:
            p('## Error-like constants in the decompile (value: names in include/ | used in)')
            for v in sorted(vals):
                names = idx.errnames(v)
                p('  0x%08X: %s | %s' % (v, ', '.join('%s [%s]' % (n, idx.where[n]) for n in names[:3])
                                        if names else '** no name', ', '.join(sorted(vals[v])[:6])))
    if srcdir and os.path.isdir(srcdir):
        p('')
        p('## Existing source in %s' % os.path.relpath(srcdir, reidx.ROOT))
        for f in sorted(os.listdir(srcdir)):
            fp = os.path.join(srcdir, f)
            if os.path.isfile(fp):
                p('  %s (%d lines)' % (f, sum(1 for _ in open(fp, errors='replace'))))
    txt = '\n'.join(out) + '\n'
    open('%s/brief.md' % W, 'w').write(txt)
    sys.stdout.write(txt)


main()
