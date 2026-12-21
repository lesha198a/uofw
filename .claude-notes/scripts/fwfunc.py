#!/usr/bin/env python3
"""fwfunc <module> <name|0xADDR|ADDR-ADDR|all>... [c|asm|both] [--raw] [--src kd/<dir>]

Show functions of a module prepared by fwmod: the Ghidra C, then the disassembly. Several at once, or a range of
addresses (every function that starts in it), or 'all'. The output is compacted unless --raw:
  C:   no blank lines; FUN_xxxxxxxx renamed to the name the uOFW source gives that address (or the export name);
       error-like constants (0x8xxxxxxx, also written negative by Ghidra) followed by /* SCE_ERROR_... */.
  asm: 'ADDR: insn operands' without the opcode/ascii columns; "; Data ref" lines kept but shortened.
The source dir is found from the Makefiles (TARGET = <module>, or <module> without _0Ng), or given with --src.
"""
import glob
import os
import re
import signal
import sys

signal.signal(signal.SIGPIPE, signal.SIG_DFL)

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import reidx  # noqa: E402


def find_src(m):
    base = re.sub(r'_\d\dg$', '', m)
    for mk in glob.glob(reidx.ROOT + '/src/kd/*/Makefile'):
        t = re.search(r'^TARGET\s*=\s*(\S+)', open(mk, errors='replace').read(), re.M)
        if t and t.group(1) in (m, base):
            return os.path.dirname(mk)
    d = reidx.ROOT + '/src/kd/' + base
    return d if os.path.isdir(d) else None


def main():
    args = sys.argv[1:]
    raw = '--raw' in args
    args = [a for a in args if a != '--raw']
    src = None
    if '--src' in args:
        i = args.index('--src')
        src = args[i + 1]
        del args[i:i + 2]
        src = os.path.join(reidx.ROOT, src if src.startswith('src/') else 'src/' + src)
    if len(args) < 2:
        sys.exit(__doc__)
    what = 'both'
    if args[-1] in ('c', 'asm', 'both'):
        what = args.pop()
    m, queries = args[0], args[1:]
    W = '%s/%s' % (reidx.WORK, m)
    if not os.path.exists(W + '/%s.dis' % m):
        sys.exit('fwfunc: run fwmod %s first' % m)
    funcs = reidx.parse_dis(W + '/%s.dis' % m)
    gh = reidx.ghidra_funcs(W + '/%s.ghidra.c' % m) if os.path.exists(W + '/%s.ghidra.c' % m) else {}
    src = src or find_src(m)
    names = {}
    for a, (gname, _) in gh.items():
        if not gname.startswith('FUN_'):
            names[a] = gname
    names.update(reidx.src_addresses(src))
    byname = {f['name']: f['addr'] for f in funcs}
    byname.update({n: a for a, n in names.items()})
    byname.update({g: a for a, (g, _) in gh.items()})
    addrs = []
    for q in queries:
        if q == 'all':
            addrs += [f['addr'] for f in funcs]
        elif re.match(r'^(0x)?[0-9A-Fa-f]+-(0x)?[0-9A-Fa-f]+$', q):
            lo, hi = (int(x, 16) for x in q.split('-'))
            addrs += [f['addr'] for f in funcs if lo <= f['addr'] < hi]
        elif q.lower().startswith('0x'):
            addrs.append(int(q, 16))
        elif q in byname:
            addrs.append(byname[q])
        else:
            sys.exit('fwfunc: %s not found in %s' % (q, m))
    idx = None if raw else reidx.HeaderIndex()
    disl = open(W + '/%s.dis' % m, errors='replace').read().split('\n')
    starts = {}
    for i, line in enumerate(disl):
        mm = re.match(r'^; Subroutine \S+ - Address 0x([0-9A-F]{8})', line)
        if mm:
            starts[int(mm.group(1), 16)] = i

    def fixc(line):
        line = re.sub(r'\bFUN_([0-9a-f]{8})\b', lambda mm: names.get(int(mm.group(1), 16), mm.group(0)), line)

        def err(mm):
            v = int(mm.group(2), 16)
            if mm.group(1):
                v = (-v) & 0xFFFFFFFF
            if not 0x80000000 <= v < 0x90000000:
                return mm.group(0)
            n = idx.errnames(v)
            return '0x%08X /* %s */' % (v, n[0] if n else '?')
        return re.sub(r'(-)?0x([0-9a-fA-F]{8})\b', err, line)

    for a in addrs:
        nm = names.get(a, gh[a][0] if a in gh else '%08X' % a)
        if what != 'asm':
            if a not in gh:
                print('// (no Ghidra function at 0x%08X)' % a)
            else:
                print('// ==== %s @ 0x%08X' % (nm, a))
                for line in gh[a][1]:
                    if raw:
                        print(line)
                    elif line.strip():
                        print(fixc(line))
        if what != 'c':
            if a not in starts:
                print('; (no subroutine at 0x%08X)' % a)
                continue
            i = starts[a]
            print(disl[i] if raw else '; ==== %s @ 0x%08X' % (nm, a))
            i += 1
            seen = set()
            while i < len(disl) and not disl[i].startswith('; Subroutine'):
                line = disl[i]
                i += 1
                if raw:
                    print(line)
                    continue
                mm = re.match(r'^\t0x([0-9A-F]{8}): 0x[0-9A-F]{8} .{6} - (\S+)\s*(.*)', line)
                if mm:
                    print('%X: %-6s %s' % (int(mm.group(1), 16), mm.group(2), mm.group(3).rstrip()))
                elif line.startswith('; Data ref'):
                    if line[:21] not in seen:
                        seen.add(line[:21])
                        print(';   ' + line[2:80].rstrip())
                elif re.match(r'^(loc_|\w+:)', line):
                    print(line.split('\t')[0].split(';')[0].rstrip() + (
                        '  ; ' + str(len(re.findall('0x', line))) + ' refs' if 'Refs:' in line else ''))
                elif line.strip():
                    print(line.rstrip())


main()
