#!/usr/bin/env python3
"""stublibs: which lib/*.a provides which import NID / symbol (host-side, no toolchain: parses the ar archives and
their ELF32 stub objects directly).

  libmap <fwmodule> [kd/<dir>]   the LIBS line the module needs (from the original's imports), NIDs no lib in lib/
                                 provides (make them with mkstubs), and with kd/<dir>: whether its Makefile LIBS
                                 (+ build.mak's defaults) exist and cover every import. Exit 1 on a problem.
  libmap --sym NAME...           which lib/*.a defines these symbols (for 'undefined reference to NAME')

Used by modprep (manifest), plancheck (scaffolding) and gate (link errors).
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import reidx  # noqa: E402

LIB = os.path.join(reidx.ROOT, 'lib')


def _ar_members(path):
    data = open(path, 'rb').read()
    if not data.startswith(b'!<arch>\n'):
        return
    i, names = 8, b''
    while i + 60 <= len(data):
        hdr = data[i:i + 60]
        name, size = hdr[:16].decode('latin1').strip(), int(hdr[48:58].decode().strip() or 0)
        body = data[i + 60:i + 60 + size]
        if name == '//':
            names = body
        elif name.startswith('/') and name[1:].isdigit() and names:
            off = int(name[1:])
            yield names[off:names.index(b'\n', off)].decode('latin1').rstrip('/'), body
        elif name not in ('/', '/SYM64/'):
            yield name.rstrip('/'), body
        i += 60 + size + (size & 1)


def _elf_info(b):
    """-> (library names, NIDs, defined global symbols) of one ELF32 LE object."""
    if b[:4] != b'\x7fELF' or b[4] != 1:
        return set(), set(), set()
    shoff, = struct.unpack_from('<I', b, 32)
    shentsize, shnum, shstrndx = struct.unpack_from('<HHH', b, 46)
    secs = [struct.unpack_from('<IIIIIIIIII', b, shoff + k * shentsize) for k in range(shnum)]

    def sdata(s):
        return b[s[4]:s[4] + s[5]]
    shstr = sdata(secs[shstrndx])

    def sname(s):
        return shstr[s[0]:shstr.index(b'\0', s[0])].decode('latin1')
    libs, nids, syms = set(), set(), set()
    for s in secs:
        n = sname(s)
        if n == '.rodata.sceNid':
            d = sdata(s)
            nids |= {struct.unpack_from('<I', d, k)[0] for k in range(0, len(d) - 3, 4)}
        elif n == '.rodata.sceResident':
            libs |= {x.decode('latin1') for x in sdata(s).split(b'\0') if re.match(rb'^[A-Za-z_]\w+$', x)}
        elif s[1] == 2:  # SHT_SYMTAB
            strtab = sdata(secs[s[6]])
            d = sdata(s)
            for k in range(0, len(d), 16):
                st_name, st_value, st_size, st_info, st_other, st_shndx = struct.unpack_from('<IIIBBH', d, k)
                if st_info >> 4 in (1, 2) and st_shndx != 0 and st_name:
                    syms.add(strtab[st_name:strtab.index(b'\0', st_name)].decode('latin1'))
    return libs, nids, syms


_INDEX = None


def index():
    """{ 'libFoo.a': dict(libs=set, nids=set, syms=set) } over lib/*.a"""
    global _INDEX
    if _INDEX is None:
        _INDEX = {}
        for f in sorted(os.listdir(LIB)):
            if not f.endswith('.a'):
                continue
            e = dict(libs=set(), nids=set(), syms=set())
            for _, body in _ar_members(os.path.join(LIB, f)):
                l, n, s = _elf_info(body)
                e['libs'] |= l
                e['nids'] |= n
                e['syms'] |= s
            _INDEX[f] = e
    return _INDEX


def default_libs():
    t = open(os.path.join(LIB, 'build.mak')).read()
    m = re.search(r'^LIBS\s*:=\s*(.*)$', t, re.M)
    return re.findall(r'-l(\S+)', m.group(1)) if m else []


def makefile_libs(d):
    t = open(os.path.join(reidx.ROOT, 'src', d, 'Makefile')).read().replace('\\\n', ' ')
    return [x for m in re.finditer(r'^LIBS\s*[:+]?=\s*(.*)$', t, re.M) for x in re.findall(r'-l(\S+)', m.group(1))]


def resolve(imports):
    """imports = [dict(name, nids)] -> per import: dict(name, archive or None, missing=set of NIDs not in it,
    candidates=[archives that provide some])"""
    idx = index()
    out = []
    for imp in imports:
        nids = set(imp['nids'])
        cands = sorted(((len(nids & e['nids']), imp['name'] in e['libs'], a) for a, e in idx.items()
                        if nids & e['nids']), reverse=True)
        best = cands[0][2] if cands else None
        out.append(dict(name=imp['name'], archive=best, missing=nids - idx[best]['nids'] if best else nids,
                        candidates=[a for _, _, a in cands]))
    return out


def fw_imports(m):
    ie = reidx.parse_impexp('%s/%s/%s.impexp' % (reidx.WORK, m, m))
    return [dict(name=l['name'], nids=[nid for nid, _, _ in l['funcs'] + l['vars']],
                 names={nid: n for nid, _, n in l['funcs'] + l['vars']}) for l in ie['imports']]


def libs_line(res):
    """the LIBS line a module needs (build.mak's defaults left out), in import order"""
    dflt, seen, out = set(default_libs()), set(), []
    for r in res:
        if r['archive']:
            n = r['archive'][3:-2]
            if n not in dflt and n not in seen:
                seen.add(n)
                out.append('-l' + n)
    return 'LIBS = ' + ' '.join(out)


def check_module(m, d=None):
    """-> (problems, LIBS line); problems name the fix."""
    imps = fw_imports(m)
    res = resolve(imps)
    probs = []
    for r, imp in zip(res, imps):
        for nid in sorted(r['missing']):
            probs.append('import %s 0x%08X (%s): no lib/*.a provides it; add it with mkstubs (to %s)' % (
                r['name'], nid, imp['names'].get(nid, '?'), r['archive'] or 'a new lib' + r['name'] + '.a'))
    if d:
        have = makefile_libs(d) + default_libs()
        idx = index()
        for n in makefile_libs(d):
            if 'lib%s.a' % n not in idx:
                probs.append('Makefile LIBS: -l%s but there is no lib/lib%s.a' % (n, n))
        linked = set().union(*[idx['lib%s.a' % n]['nids'] for n in have if 'lib%s.a' % n in idx])
        for r, imp in zip(res, imps):
            lack = set(imp['nids']) - linked - r['missing']
            if lack:
                probs.append('Makefile LIBS: import %s needs %s (lacks %s)' % (
                    r['name'], '-l' + r['archive'][3:-2],
                    ', '.join(imp['names'].get(n, '0x%08X' % n) for n in sorted(lack))))
    return probs, libs_line(res)


def who_defines(syms):
    idx = index()
    return {s: sorted(a for a, e in idx.items() if s in e['syms']) for s in syms}


def main():
    a = sys.argv[1:]
    if not a:
        sys.exit(__doc__)
    if a[0] == '--sym':
        for s, libs in who_defines(a[1:]).items():
            print('%s: %s' % (s, ' '.join('-l' + x[3:-2] for x in libs) or 'NOT IN lib/ (mkstubs)'))
        return
    d = a[1][4:] if len(a) > 1 and a[1].startswith('src/') else (a[1] if len(a) > 1 else None)
    probs, line = check_module(a[0], d)
    print(line)
    for p in probs:
        print(p)
    print('LIBS OK' if not probs else 'LIBS: %d problems' % len(probs))
    sys.exit(1 if probs else 0)


if __name__ == '__main__':
    main()
