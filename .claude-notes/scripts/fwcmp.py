#!/usr/bin/env python3
"""Compare a built module ELF to the original 6.60 PRX, function by function.

Usage: python3 -I fwcmp.py <orig.prx> <built.elf> <srcdir> [-d orig.dis] [-v NAME...]

Pairs functions by the "Address 0x..." comment above each definition in <srcdir>/*.c/*.S, takes each original
function's extent as [its address, next original function address) and the built one's from its ELF symbol, and
compares the instruction words. Fields with a relocation in the built ELF (.rel.text: R_MIPS_26 -> low 26 bits,
HI16/LO16 -> low 16 bits, R_MIPS_32 -> word) are masked in both, since targets move when anything before them
changes size; the original PRX's own relocations (prxrel.py) are masked too. Output: one line per function (EXACT / DIFF n/m words / SIZE orig vs built), then totals.
-d: prxtool -w disassembly of the original; its "; Subroutine ... - Address" starts bound the original extents (else
only the addresses found in the sources do). -v NAME prints a side-by-side word diff for those functions; with -x DIR it instead writes DIR/NAME.{orig,built}.bin
(trimmed instruction words) and DIR/NAME.addr ("origaddr builtaddr", hex) for scripts/fwdiff.
"""
import glob
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from prxrel import prx_relocs  # noqa: E402


def elf_sections(data):
    shoff, = struct.unpack_from('<I', data, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from('<HHH', data, 0x2E)
    secs = []
    for i in range(shnum):
        secs.append(struct.unpack_from('<IIIIIIIIII', data, shoff + i * shentsize))
    strtab = secs[shstrndx]
    def name(off):
        s = data[strtab[4] + off:]
        return s[:s.index(b'\0')].decode()
    return [(name(s[0]),) + s for s in secs]


def load_built(path):
    data = open(path, 'rb').read()
    secs = elf_sections(data)
    byname = {s[0]: (i, s) for i, s in enumerate(secs)}
    text_idx, text = byname['.text']
    # (name, sh_name, type, flags, addr, offset, size, link, info, align, entsize)
    code = {}
    for i, s in enumerate(secs):
        if s[2] == 1 and (s[3] & 4):  # PROGBITS + EXECINSTR
            for off in range(0, s[6], 4):
                code[s[4] + off] = struct.unpack_from('<I', data, s[5] + off)[0]
    masks = {}
    types = {}
    for i, s in enumerate(secs):
        if s[2] == 9:  # SHT_REL
            target = secs[s[8]]
            if not (target[3] & 4):
                continue
            for off in range(0, s[6], 8):
                r_off, r_info = struct.unpack_from('<II', data, s[5] + off)
                t = r_info & 0xFF
                a = target[4] + r_off
                m = {4: 0x03FFFFFF, 5: 0xFFFF, 6: 0xFFFF, 2: 0xFFFFFFFF}.get(t, 0)
                masks[a] = masks.get(a, 0) | m
                types[a] = t
    _, symtab = byname['.symtab']
    strsec = secs[symtab[7]]
    syms = {}
    allv = set()
    for off in range(0, symtab[6], 16):
        st_name, st_value, st_size, st_info, st_other, st_shndx = struct.unpack_from('<IIIBBH', data, symtab[5] + off)
        if st_info & 0xF not in (0, 2) or st_shndx == 0 or st_shndx >= len(secs) or not (secs[st_shndx][3] & 4):
            continue
        s = data[strsec[5] + st_name:]
        n = s[:s.index(b'\0')].decode()
        if not n or n.startswith(('$', '.')):
            continue
        allv.add(st_value)
        if st_info & 0xF == 2 or n not in syms:
            syms[n] = (st_value, st_size)
    ends = sorted(allv) + [max(code) + 4]
    for n, (v, sz) in syms.items():
        if sz == 0:
            syms[n] = (v, next(e for e in ends if e > v) - v)
    return code, masks, syms, types


def load_orig(path):
    data = open(path, 'rb').read()
    phoff, = struct.unpack_from('<I', data, 0x1C)
    p_type, p_offset, p_vaddr, p_paddr, p_filesz = struct.unpack_from('<IIIII', data, phoff)
    words = {p_vaddr + o: struct.unpack_from('<I', data, p_offset + o)[0] for o in range(0, p_filesz, 4)}
    rmask = {4: 0x03FFFFFF, 5: 0xFFFF, 6: 0xFFFF, 2: 0xFFFFFFFF}
    return words, {a: rmask[t] for a, t in prx_relocs(data).items()}, prx_relocs(data)


def src_addresses(srcdir, syms):
    """name -> original address. The comment's own name wins when the ELF has it (thunk macros, asm blocks)."""
    out = {}
    pend = None
    for f in sorted(glob.glob(os.path.join(srcdir, '*.c')) + glob.glob(os.path.join(srcdir, '*.S'))):
        for line in open(f, errors='replace'):
            m = re.search(r'Subroutine\s+(\S+)\s+-\s+Address 0x([0-9A-Fa-f]{8})', line) or \
                re.search(r'()Address 0x([0-9A-Fa-f]{8})', line)
            if m:
                if m.group(1) in syms:
                    out[m.group(1)] = int(m.group(2), 16)
                    pend = None
                else:
                    pend = int(m.group(2), 16)
                continue
            line = re.sub(r'__attribute__\s*\(\(.*?\)\)\s*', '', line)
            if pend is None:
                continue
            m = re.match(r'(?:[A-Za-z_][\w \t\*\(\),]*?[\s\*])?([A-Za-z_]\w*)\s*\((?!\*)', line) if not line[:1].isspace() else None
            m2 = re.match(r'\s*(?:\.globl|\.ent)?\s*([A-Za-z_]\w*):', line)
            if line.startswith(('#', '/', ' *', '*')) or not line.strip():
                continue
            if m and not line.rstrip().endswith(';'):
                out[m.group(1)] = pend
                pend = None
            elif m2:
                out[m2.group(1)] = pend
                pend = None
    return out


def main():
    args = sys.argv[1:]
    verbose = set()
    if '-v' in args:
        i = args.index('-v')
        verbose = set(args[i + 1:])
        args = args[:i]
    dumpdir = None
    if '-x' in args:
        i = args.index('-x')
        dumpdir = args[i + 1]
        del args[i:i + 2]
    dis = None
    if '-d' in args:
        i = args.index('-d')
        dis = args[i + 1]
        del args[i:i + 2]
    orig_path, elf_path, srcdir = args
    orig, omasks, orels = load_orig(orig_path)
    code, masks, syms, btypes = load_built(elf_path)
    addrs = src_addresses(srcdir, syms)
    bounds = set(addrs.values())
    if dis:
        for line in open(dis, errors='replace'):
            m = re.match(r'; Subroutine \S+ - Address 0x([0-9A-Fa-f]{8})', line)
            if m:
                bounds.add(int(m.group(1), 16))
        known = set(addrs.values())
        for b in sorted(bounds - known):
            print(f'{b:08X} {"(no source address comment)":48s} UNMAPPED')
    starts = sorted(bounds)
    end_of_text = max(orig) + 4
    nexts = {a: (starts[i + 1] if i + 1 < len(starts) else end_of_text) for i, a in enumerate(starts)}
    exact = diff = size = missing = 0
    exact_words = total_words = 0
    for name, oaddr in sorted(addrs.items(), key=lambda kv: kv[1]):
        if name not in syms:
            print(f'{oaddr:08X} {name:48s} NOSYM')
            missing += 1
            continue
        baddr, bsize = syms[name]
        olen = nexts[oaddr] - oaddr
        # The original ranges include alignment padding (nops) before the next function: trim it from both.
        def trim(base, n, get):
            while n > 0 and get(base + n - 4) == 0:
                n -= 4
            return n
        olen_t = trim(oaddr, olen, lambda a: orig.get(a, 0))
        blen_t = trim(baddr, bsize, lambda a: code.get(a, 0))
        n = min(olen_t, blen_t) // 4
        same = 0
        rows = []
        for k in range(n):
            ow, bw = orig.get(oaddr + 4 * k, 0), code.get(baddr + 4 * k, 0)
            m = ~(masks.get(baddr + 4 * k, 0) | omasks.get(oaddr + 4 * k, 0)) & 0xFFFFFFFF
            ok = (ow & m) == (bw & m)
            same += ok
            rows.append((k, ow, bw, ok))
        total_words += max(olen_t, blen_t) // 4
        exact_words += same
        if olen_t != blen_t:
            size += 1
            status = f'SIZE {olen_t:5d} vs {blen_t:5d}, {same}/{n} words same'
        elif same == n:
            exact += 1
            status = 'EXACT'
        else:
            diff += 1
            status = f'DIFF {n - same}/{n} words'
        print(f'{oaddr:08X} {name:48s} {status}')
        if name in verbose and dumpdir:
            with open(os.path.join(dumpdir, name + '.orig.bin'), 'wb') as f:
                f.write(b''.join(struct.pack('<I', orig.get(oaddr + 4 * k, 0)) for k in range(olen_t // 4)))
            with open(os.path.join(dumpdir, name + '.built.bin'), 'wb') as f:
                f.write(b''.join(struct.pack('<I', code.get(baddr + 4 * k, 0)) for k in range(blen_t // 4)))
            with open(os.path.join(dumpdir, name + '.addr'), 'w') as f:
                f.write(f'{oaddr:x} {baddr:x}\n')
            with open(os.path.join(dumpdir, name + '.rel'), 'w') as f:
                for k in range(olen_t // 4):
                    if oaddr + 4 * k in orels:
                        f.write(f'o {4 * k:x} {orels[oaddr + 4 * k]}\n')
                for k in range(blen_t // 4):
                    t = btypes.get(baddr + 4 * k)
                    if t in (2, 4, 5, 6):
                        f.write(f'b {4 * k:x} {t}\n')
            with open(os.path.join(dumpdir, 'built2orig'), 'w') as f:
                for n2, a2 in addrs.items():
                    if n2 in syms:
                        f.write(f'{syms[n2][0]:x} {a2:x}\n')
            with open(os.path.join(dumpdir, 'built.syms'), 'w') as f:
                for n2, (v, _) in sorted(syms.items(), key=lambda kv: kv[1]):
                    f.write(f'{v:x} {n2}\n')
        elif name in verbose:
            for k, ow, bw, ok in rows:
                print(f'    +{4 * k:04X}  {ow:08X}  {bw:08X}  {"" if ok else "<<"}')
    print(f'\nfunctions: {len(addrs)}  exact: {exact}  same size, words differ: {diff}  size differs: {size}'
          f'  no symbol: {missing}')
    print(f'words matching (masked relocations): {exact_words}/{total_words}'
          f' ({100.0 * exact_words / max(total_words, 1):.1f}%)')


main()
