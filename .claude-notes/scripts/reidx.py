"""Shared helpers for the RE scripts: firmware work dir parsing and an index of the repo's headers.

Firmware side (made by fwmod in ~/dev/psp-fw/work/<m>/): <m>.impexp, <m>.dis, <m>.ghidra.c.
Repo side: every #define / enum constant with an integer value in include/, and every identifier that appears
followed by '(' in a header (good enough to tell whether an import has a prototype).
"""
import glob
import os
import re
import struct

HOME = os.path.expanduser('~')
FW = HOME + '/dev/psp-fw'
WORK = FW + '/work'
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))


def find_prx(m):
    for d in ('kd', 'vsh/module'):
        p = '%s/660/F0/%s/%s.prx' % (FW, d, m)
        if os.path.exists(p):
            return p, d
    return None, None


def parse_impexp(path):
    """-> dict(info={name, attr, version, gp}, exports=[lib], imports=[lib]); lib = dict(name, flags, funcs, vars)
    with funcs/vars = [(nid, addr, name)]."""
    info, exports, imports = {}, [], []
    cur, sect, kind = None, None, None
    for line in open(path, errors='replace'):
        line = line.rstrip('\n')
        m = re.match(r'^(Name|Attrib|Version|GP):\s+(\S+)', line)
        if m and cur is None:
            info[m.group(1).lower()] = m.group(2)
            continue
        if line == 'Exports:':
            sect = exports
        elif line == 'Imports:':
            sect = imports
        m = re.match(r'^(?:Export|Import) \d+, Name (\S+), Functions \d+, Variables \d+, flags ([0-9A-Fa-f]+)', line)
        if m:
            cur = dict(name=m.group(1), flags=int(m.group(2), 16), funcs=[], vars=[])
            sect.append(cur)
            continue
        if line == 'Functions:':
            kind = 'funcs'
        elif line == 'Variables:':
            kind = 'vars'
        m = re.match(r'^0x([0-9A-F]{8}) \[0x([0-9A-F]{8})\] - (\S+)', line)
        if m and cur is not None:
            cur[kind].append((int(m.group(1), 16), int(m.group(2), 16), m.group(3)))
    return dict(info=info, exports=exports, imports=imports)


def parse_dis(path):
    """-> list of functions: dict(addr, name, size, refs=[caller addrs], calls=[names], data=[addrs], insns)."""
    funcs, cur = [], None
    for line in open(path, errors='replace'):
        m = re.match(r'^; Subroutine (\S+) - Address 0x([0-9A-F]{8})', line)
        if m:
            cur = dict(name=m.group(1), addr=int(m.group(2), 16), refs=[], calls=[], data=[], insns=0, last=0)
            funcs.append(cur)
            continue
        if cur is None:
            continue
        if line.startswith(cur['name'] + ':') and '; Refs:' in line:
            cur['refs'] = [int(x, 16) for x in re.findall(r'0x([0-9A-F]{8})', line)]
            continue
        m = re.match(r'^\t0x([0-9A-F]{8}): 0x[0-9A-F]{8} .{6} - (\S+)\s*(.*)', line)
        if m:
            cur['insns'] += 1
            cur['last'] = int(m.group(1), 16)
            if m.group(2) in ('jal', 'j') and not m.group(3).startswith('loc_'):
                cur['calls'].append(m.group(3).strip())
            continue
        m = re.match(r'^; Data ref 0x([0-9A-F]{8})', line)
        if m:
            cur['data'].append(int(m.group(1), 16))
    for f in funcs:
        f['size'] = f['last'] + 4 - f['addr'] if f['insns'] else 0
    return funcs


def ghidra_funcs(path):
    """-> dict addr -> (ghidra name, list of lines)."""
    out, cur = {}, None
    for line in open(path, errors='replace'):
        m = re.match(r'^// ==== (\S+) @ 0x([0-9A-Fa-f]+)', line)
        if m:
            cur = int(m.group(2), 16)
            out[cur] = (m.group(1), [])
            continue
        if cur is not None:
            out[cur][1].append(line.rstrip('\n'))
    return out


def segments(prx):
    data = open(prx, 'rb').read()
    phoff, = struct.unpack_from('<I', data, 0x1C)
    phnum, = struct.unpack_from('<H', data, 0x2C)
    segs = []
    for i in range(phnum):
        p_type, off, vaddr, paddr, filesz, memsz = struct.unpack_from('<6I', data, phoff + i * 32)
        if p_type == 1:
            segs.append((vaddr, off, filesz, memsz))
    return data, segs


def read_u32(prx, addr):
    data, segs = segments(prx)
    for vaddr, off, filesz, memsz in segs:
        if vaddr <= addr < vaddr + filesz:
            return struct.unpack_from('<I', data, off + addr - vaddr)[0]
    return None


def read_cstr(data, segs, addr, maxlen=200):
    for vaddr, off, filesz, memsz in segs:
        if vaddr <= addr < vaddr + filesz:
            s = data[off + addr - vaddr: off + addr - vaddr + maxlen]
            s = s.split(b'\0')[0]
            if len(s) >= 3 and all(32 <= c < 127 or c in (9, 10, 13) for c in s):
                return s.decode()
            return None
    return None


_INT = r'(-?(?:0x[0-9A-Fa-f]+|\d+))[uUlL]*'


class HeaderIndex:
    """Integer constants (value -> [names]) and called identifiers of include/."""

    def __init__(self, root=ROOT):
        self.consts = {}
        self.where = {}
        self.text_by_file = {}
        for p in glob.glob(root + '/include/**/*.h', recursive=True):
            rel = os.path.relpath(p, root)
            txt = open(p, 'rb').read().decode('utf-8', 'replace')
            self.text_by_file[rel] = txt
            for m in re.finditer(r'^\s*#\s*define\s+(\w+)\s+\(?' + _INT + r'\)?\s*(?:/[/*].*)?$', txt, re.M):
                self._add(m.group(1), m.group(2), rel)
            for m in re.finditer(r'^\s*(\w+)\s*=\s*\(?' + _INT + r'\)?\s*,?\s*(?:/[/*].*)?$', txt, re.M):
                self._add(m.group(1), m.group(2), rel)
        self.calls = {}
        for rel, txt in self.text_by_file.items():
            for m in re.finditer(r'\b([A-Za-z_]\w*)\s*\(', txt):
                self.calls.setdefault(m.group(1), rel)

    def _add(self, name, val, rel):
        try:
            v = int(val, 0) & 0xFFFFFFFF
        except ValueError:
            return
        self.consts.setdefault(v, []).append(name)
        self.where[name] = rel

    def errnames(self, v):
        """Names for an error-looking value, best first."""
        names = self.consts.get(v & 0xFFFFFFFF, [])
        return sorted(names, key=lambda n: (not n.startswith('SCE_ERROR'), 'ERROR' not in n, len(n)))

    def declared(self, name):
        return self.calls.get(name)


def src_addresses(srcdir):
    """-> dict addr -> name from '/* Subroutine NAME - Address 0x... */' comments in a uOFW source dir."""
    out = {}
    if not srcdir or not os.path.isdir(srcdir):
        return out
    for p in glob.glob(srcdir + '/*.[ch]'):
        for m in re.finditer(r'Subroutine\s+(\S+)\s+-\s+Address\s+0x([0-9A-Fa-f]+)', open(p, errors='replace').read()):
            out[int(m.group(2), 16)] = m.group(1)
    return out
