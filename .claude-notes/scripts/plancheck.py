#!/usr/bin/env python3
"""plancheck <fwmodule> [plan.json]: validate a planner's plan.json (and the scaffolding it wrote) against
modprep's manifest.json. Prints one line per problem and 'PLAN OK' / 'PLAN FAILED (n problems)'; exit 1 on failure.

plan.json (default: .claude-notes/pipeline/<fwmodule>/plan.json):
{
  "module": "<fwmodule>", "dir": "kd/<dir>", "target": "<Makefile TARGET>",
  "files": [{"name": "foo.c", "start": "0x0", "end": "0x1130"}, ...],          # address order, contiguous
  "functions": {"0x0": {"name": "module_start", "static": false, "proto": "s32 module_start(SceSize, void *)"}, ...},
  "globals": [{"addr": "0x1300", "name": "g_foo", "type": "SceUID", "size": 4, "file": "foo.c"}],
  "structs": [{"name": "SceFoo", "size": 16, "header": "foo_int.h", "fields": [["0x0", "u32", "unk0"], ...]}],
  "headers": {"include/foo_kernel.h": "what to add"},                         # optional
  "batches": [["0x0", "0x8", ...], ...],                                       # each batch inside one file
  "questions": ["..."]
}
Checks: every manifest function appears exactly once (no extras), names are unique C identifiers, exported
functions keep their NID in exports.exp under the planned name, file ranges are contiguous, cover the code
(minus import stubs and data inside code) and fall on function boundaries, batches cover every function once
and stay inside one file, Makefile OBJS follow the file order, the top Makefile builds the module.
Against the original PRX: exports.exp library names/version/attr and NIDs per library, SCE_MODULE_INFO attributes
and version, Makefile LIBS provide every imported NID (stublibs), every top-Makefile MODULES entry is a module dir.
"""
import hashlib, json, os, re, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import reidx
import stublibs

IDENT = re.compile(r'^[A-Za-z_][A-Za-z0-9_]*$')


def h(x):
    return int(x, 16) if isinstance(x, str) else int(x)


def hash_nid(name):
    """NID of PSP_EXPORT_*_HASH(name): first 4 bytes of SHA-1(name), little endian (as psp-build-exports)"""
    return int.from_bytes(hashlib.sha1(name.encode()).digest()[:4], 'little')


def module_h_values():
    v = {}
    for mm in re.finditer(r'\b(SCE_MODULE_\w+)\s*=\s*(0x[0-9A-Fa-f]+|\d+)',
                          open(os.path.join(reidx.ROOT, 'include/common/module.h')).read()):
        v[mm.group(1)] = int(mm.group(2), 0)
    return v


def check_original(m, d, sd):
    """scaffolding vs the original PRX (impexp): exports.exp, SCE_MODULE_INFO, LIBS"""
    errs = []
    ie = reidx.parse_impexp('%s/%s/%s.impexp' % (reidx.WORK, m, m))
    exp = os.path.join(sd, 'exports.exp')
    if os.path.exists(exp):
        txt = open(exp, errors='replace').read()
        mine = {}
        for blk in re.finditer(r'PSP_EXPORT_START\(\s*(\w+)\s*,\s*(0x[0-9A-Fa-f]+|\d+)\s*,\s*(0x[0-9A-Fa-f]+|\d+)\s*\)'
                               r'(.*?)PSP_EXPORT_END', txt, re.S):
            mine[blk.group(1)] = (int(blk.group(2), 0), int(blk.group(3), 0),
                                  {int(x, 16) for x in re.findall(r'_NID\(\s*\w+\s*,\s*(0x[0-9A-Fa-f]+)', blk.group(4))} |
                                  {hash_nid(x) for x in re.findall(r'_HASH\(\s*(\w+)\s*\)', blk.group(4))})
        for lib in ie['exports']:
            want = (lib['flags'] & 0xFFFF, lib['flags'] >> 16)
            if lib['name'] not in mine:
                errs.append('exports.exp: library %s missing: PSP_EXPORT_START(%s, 0x%04X, 0x%04X)'
                            % (lib['name'], lib['name'], want[0], want[1]))
                continue
            ver, attr, nids = mine[lib['name']]
            if (ver, attr) != want:
                errs.append('exports.exp: PSP_EXPORT_START(%s, 0x%04X, 0x%04X), the original has (%s, 0x%04X, 0x%04X)'
                            % (lib['name'], ver, attr, lib['name'], want[0], want[1]))
            if lib['name'] != 'syslib':
                fw = {n for n, _, _ in lib['funcs'] + lib['vars']}
                if nids != fw:
                    errs.append('exports.exp: %s NIDs: missing %s, extra %s' % (
                        lib['name'], ' '.join('0x%08X' % n for n in sorted(fw - nids)) or '-',
                        ' '.join('0x%08X' % n for n in sorted(nids - fw)) or '-'))
        for n in set(mine) - {l['name'] for l in ie['exports']}:
            errs.append('exports.exp: library %s is not exported by the original' % n)
    # SCE_MODULE_INFO
    vals = module_h_values()
    found = False
    for f in sorted(os.listdir(sd)) if os.path.isdir(sd) else []:
        if not f.endswith('.c'):
            continue
        mm = re.search(r'SCE_MODULE_INFO\(\s*"([^"]*)"\s*,(.*?),\s*(\d+)\s*,\s*(\d+)\s*\)', open(os.path.join(sd, f)).read(), re.S)
        if not mm:
            continue
        found = True
        a = 0
        for tok in re.findall(r'\w+', mm.group(2)):
            a |= vals[tok] if tok in vals else int(tok, 0) if re.match(r'^(0x[0-9A-Fa-f]+|\d+)$', tok) else 0
        want = int(ie['info'].get('attrib', '0'), 16)
        major, _, minor = ie['info'].get('version', '0.0').partition('.')
        if a != want:
            errs.append('%s: SCE_MODULE_INFO attributes 0x%04X, the original has 0x%04X (see manifest.md Scaffolding)'
                        % (f, a, want))
        if (int(mm.group(3)), int(mm.group(4))) != (int(major), int(minor or 0)):
            errs.append('%s: SCE_MODULE_INFO version %s.%s, the original has %s' % (f, mm.group(3), mm.group(4),
                                                                                  ie['info'].get('version')))
        if mm.group(1) != ie['info'].get('name'):
            errs.append('%s: SCE_MODULE_INFO name %r, the original has %r' % (f, mm.group(1), ie['info'].get('name')))
    if os.path.isdir(sd) and not found:
        errs.append('scaffold: no SCE_MODULE_INFO in src/%s/*.c' % d)
    if os.path.exists(os.path.join(sd, 'Makefile')):
        errs += stublibs.check_module(m, d)[0]
    return errs


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    m = sys.argv[1]
    planp = sys.argv[2] if len(sys.argv) > 2 else os.path.join(reidx.ROOT, '.claude-notes/pipeline', m, 'plan.json')
    man = json.load(open(os.path.join(reidx.WORK, m, 'manifest.json')))
    errs = []
    try:
        plan = json.load(open(planp))
    except Exception as e:
        print('cannot read %s: %s' % (planp, e))
        print('PLAN FAILED (1 problems)')
        sys.exit(1)

    mf = {h(f['addr']): f for f in man['functions']}
    pf = {}
    for k, v in plan.get('functions', {}).items():
        try:
            a = h(k)
        except ValueError:
            errs.append('functions: bad address key %r' % k)
            continue
        if a in pf:
            errs.append('functions: 0x%X listed twice' % a)
        pf[a] = v
    for a in sorted(set(mf) - set(pf)):
        errs.append('functions: 0x%X (%s) missing from the plan' % (a, mf[a]['name']))
    for a in sorted(set(pf) - set(mf)):
        errs.append('functions: 0x%X is not a function start in the manifest' % a)
    names = {}
    for a, v in sorted(pf.items()):
        n = v.get('name', '') if isinstance(v, dict) else ''
        if not IDENT.match(n or ''):
            errs.append('functions: 0x%X has no valid name (%r)' % (a, n))
            continue
        if n in names:
            errs.append('functions: name %s used for 0x%X and 0x%X' % (n, names[n], a))
        names[n] = a
        f = mf.get(a)
        if f and f.get('exported') and v.get('static'):
            errs.append('functions: 0x%X %s is exported but planned static' % (a, n))

    # files: contiguous, cover code minus stubs / data-in-code, on function boundaries
    files = plan.get('files', [])
    if not files:
        errs.append('files: none planned')
    starts = sorted(mf)
    ends = {h(f['end']) for f in man['functions']}
    code_end = max(h(f['end']) for f in man['functions'])
    file_of = {}
    prev_end = None
    for i, fl in enumerate(files):
        try:
            s, e = h(fl['start']), h(fl['end'])
        except (KeyError, ValueError):
            errs.append('files[%d]: needs name/start/end' % i)
            continue
        if s not in mf:
            errs.append('files: %s starts at 0x%X, not a function start' % (fl.get('name'), s))
        if e not in ends and e not in mf:
            errs.append('files: %s ends at 0x%X, not a function boundary' % (fl.get('name'), e))
        if prev_end is not None and s != prev_end:
            errs.append('files: %s starts at 0x%X but the previous file ends at 0x%X' % (fl.get('name'), s, prev_end))
        prev_end = e
        for a in starts:
            if s <= a < e:
                file_of[a] = fl.get('name')
    if files:
        if h(files[0]['start']) != starts[0]:
            errs.append('files: first file starts at %s, first function is 0x%X' % (files[0]['start'], starts[0]))
        if prev_end is not None and prev_end < code_end:
            errs.append('files: last file ends at 0x%X, last function ends at 0x%X' % (prev_end, code_end))
    for a in starts:
        if a not in file_of:
            errs.append('files: function 0x%X is in no file' % a)

    # batches
    seen = {}
    for i, b in enumerate(plan.get('batches', [])):
        fs = set()
        for x in b:
            a = h(x)
            if a in seen:
                errs.append('batches: 0x%X in batch %d and %d' % (a, seen[a], i))
            seen[a] = i
            if a not in mf:
                errs.append('batches: 0x%X is not a function' % a)
            fs.add(file_of.get(a))
        if len(fs) > 1:
            errs.append('batches: batch %d spans files %s' % (i, ', '.join(sorted(map(str, fs)))))
    if plan.get('batches'):
        for a in starts:
            if a not in seen:
                errs.append('batches: 0x%X (%s) in no batch' % (a, mf[a]['name']))

    # scaffolding: exports.exp, Makefile, top Makefile
    d = plan.get('dir', man.get('srcdir') or '')
    d = d[4:] if d.startswith('src/') else d
    sd = os.path.join(reidx.ROOT, 'src', d)
    exp = os.path.join(sd, 'exports.exp')
    if not os.path.exists(exp):
        errs.append('scaffold: %s/exports.exp missing' % d)
    else:
        txt = open(exp, errors='replace').read()
        bynid = {}
        for mm in re.finditer(r'PSP_EXPORT_(?:FUNC|VAR)_NID\(\s*(\w+)\s*,\s*(0x[0-9A-Fa-f]+)\s*\)', txt):
            bynid[int(mm.group(2), 16)] = mm.group(1)
        hashed = set(re.findall(r'PSP_EXPORT_(?:FUNC|VAR)_HASH\(\s*(\w+)\s*\)', txt))
        for a, f in sorted(mf.items()):
            if not f.get('exported') or not f.get('nid'):
                continue
            want = (pf.get(a) or {}).get('name')
            nid = h(f['nid'])
            got = bynid.get(nid)
            if got is None and want in hashed:
                continue
            if got is None:
                errs.append('exports.exp: NID 0x%08X (0x%X) not exported' % (nid, a))
            elif want and got != want:
                errs.append('exports.exp: NID 0x%08X exported as %s, plan names it %s' % (nid, got, want))
    mk = os.path.join(sd, 'Makefile')
    if not os.path.exists(mk):
        errs.append('scaffold: %s/Makefile missing' % d)
    else:
        mt = open(mk).read().replace('\\\n', ' ')
        mo = re.search(r'^OBJS\s*[:+]?=\s*(.*)$', mt, re.M)
        objs = mo.group(1).split() if mo else []
        want = [os.path.splitext(f['name'])[0] + '.o' for f in files if 'name' in f]
        if objs != want:
            errs.append('Makefile: OBJS = %s, file order wants %s' % (' '.join(objs), ' '.join(want)))
        tg = re.search(r'^TARGET\s*=\s*(\S+)', mt, re.M)
        if plan.get('target') and (not tg or tg.group(1) != plan['target']):
            errs.append('Makefile: TARGET %s, plan says %s' % (tg.group(1) if tg else None, plan['target']))
    top = open(os.path.join(reidx.ROOT, 'Makefile')).read().replace('\\\n', ' ')
    mo = re.search(r'^MODULES\s*[:+]?=\s*(.*)$', top, re.M)
    if not mo or d not in mo.group(1).split() and ('src/' + d) not in mo.group(1).split():
        errs.append('top Makefile: MODULES does not list %s' % d)

    errs += check_original(m, d, sd)
    toks = mo.group(1).split() if mo else []
    for x in toks:
        if not os.path.exists(os.path.join(reidx.ROOT, 'src', x, 'Makefile')):
            errs.append('top Makefile: MODULES entry %r is not a src/ dir with a Makefile (typo? missing space?)' % x)

    for e in errs:
        print(e)
    print('PLAN OK' if not errs else 'PLAN FAILED (%d problems)' % len(errs))
    sys.exit(1 if errs else 0)


if __name__ == '__main__':
    main()
