#!/usr/bin/env python3
"""gate <fwmodule> kd/<dir>: the script-only check after drafting/matching (pipeline Stage 3).

1. build the module (normal toolchain, -Werror); on failure: report the errors and stop
2. coverage: every manifest function has a '/* Subroutine NAME - Address 0x... */' comment, no extra ones,
   names as in plan.json (if there is one)
3. modcheck (oldbuild + fwcmp, register-blind fwdiff summary of every non-exact function, prxcmp)
Writes .claude-notes/pipeline/<fwmodule>/report.md (+ modcheck.txt) and prints the report's first lines.
Exit 0 when the build is clean, coverage is complete and prxcmp is identical (matching quality is reported only).
"""
import json, os, re, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import reidx
import stublibs

S = os.path.dirname(os.path.abspath(__file__))


def run(cmd):
    p = subprocess.run(cmd, cwd=reidx.ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return p.returncode, p.stdout


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    m, d = sys.argv[1], sys.argv[2]
    d = d[4:] if d.startswith('src/') else d
    out = os.path.join(reidx.ROOT, '.claude-notes/pipeline', m)
    os.makedirs(out, exist_ok=True)
    man = json.load(open(os.path.join(reidx.WORK, m, 'manifest.json')))
    planp = os.path.join(out, 'plan.json')
    plan = json.load(open(planp)) if os.path.exists(planp) else None
    rep = []
    ok = True

    rc, b = run([S + '/build', d])
    blines = [l for l in b.splitlines() if l.strip() and not l.startswith('===')]
    if rc:
        rep += ['# gate %s: BUILD FAILED' % m, '', '```'] + blines[:60] + ['```']
        # the build script hides the linker's own lines: get them, and say which lib/*.a has each missing symbol
        _, raw = run([S + '/psp', 'make', '-C', 'src/' + d])
        und = sorted(set(re.findall(r"undefined reference to [`'](\w+)'", raw)))
        if und:
            rep += ['', '## Undefined symbols -> the lib/*.a that defines each (fix Makefile LIBS; mkstubs only if none)']
            rep += ['- %s: %s' % (s, ' '.join('-l' + x[3:-2] for x in libs) or 'NOT IN lib/: generate it with mkstubs')
                    for s, libs in stublibs.who_defines(und).items()]
        elif 'ld returned' in raw:
            rep += ['', '## Linker output', '```'] + [l for l in raw.splitlines() if 'ld' in l or 'error' in l][:30] + ['```']
        probs, line = stublibs.check_module(m, d)
        if probs:
            rep += ['', '## libmap (the original\'s imports vs Makefile LIBS); it wants: ' + line] + ['- ' + x for x in probs]
        run([S + '/psp', 'make', '-s', '-C', 'src/' + d, 'clean'])
        open(os.path.join(out, 'report.md'), 'w').write('\n'.join(rep) + '\n')
        print('\n'.join(rep[:40]))
        sys.exit(1)

    src = reidx.src_addresses(os.path.join(reidx.ROOT, 'src', d))
    mf = {int(f['addr'], 16): f for f in man['functions']}
    cov = []
    for a in sorted(set(mf) - set(src)):
        cov.append('missing: 0x%X %s' % (a, mf[a]['name']))
    for a in sorted(set(src) - set(mf)):
        cov.append('extra (not a function start): 0x%X %s' % (a, src[a]))
    if plan:
        for k, v in plan.get('functions', {}).items():
            a = int(k, 16)
            if a in src and v.get('name') and src[a] != v['name']:
                cov.append('renamed: 0x%X plan %s, source %s' % (a, v['name'], src[a]))
    if any(not c.startswith('renamed') for c in cov):
        ok = False

    rc, mc = run([S + '/modcheck', d, m])
    open(os.path.join(out, 'modcheck.txt'), 'w').write(mc)
    stats = [l for l in mc.splitlines() if l.startswith(('functions:', 'words matching'))]
    exact = re.search(r'^exact: (.*)$', mc, re.M)
    prx = mc.split('== prxcmp', 1)[1].strip() if '== prxcmp' in mc else '(prxcmp did not run)\n' + mc[-2000:]
    if rc or 'identical' not in prx.splitlines()[0]:
        ok = False
    # per non-exact function: the register-blind summary; flag those with differences beyond reg/stack layout
    sem = mc.split('== register-blind summaries (non-exact functions)', 1)[-1].split('== prxcmp', 1)[0]
    blocks = re.findall(r'^==== (\S+)\n((?:  .*\n?)*)', sem, re.M)
    same = [n for n, body in blocks if 'same instruction multiset' in body]
    diff = [(n, body.rstrip()) for n, body in blocks if 'same instruction multiset' not in body]

    rep.append('# gate %s (src/%s): %s' % (m, d, 'PASS' if ok else 'FAIL'))
    rep.append('')
    rep.append('build: clean%s' % ('' if not blines else ' (output: %s)' % '; '.join(blines[:5])))
    rep.append('coverage: %s' % ('complete (%d functions)' % len(mf) if not cov else '%d problems' % len(cov)))
    rep += ['  ' + c for c in cov]
    rep += stats
    rep.append('exact: ' + (exact.group(1).strip() if exact else '?'))
    rep.append('same instructions, other registers/order only: ' + (' '.join(same) or '-'))
    rep.append(prx.splitlines()[0] if prx else 'prxcmp: ?')
    if len(prx.splitlines()) > 1:
        rep += ['```'] + prx.splitlines()[1:40] + ['```']
    rep.append('')
    rep.append('## Non-exact functions with instructions only on one side (read these: semantic or layout?)')
    for n, body in diff:
        rep.append('- %s' % n)
        rep += ['  ' + l.strip() for l in body.splitlines()]
    if not diff:
        rep.append('- none')
    open(os.path.join(out, 'report.md'), 'w').write('\n'.join(rep) + '\n')
    # full semantic diffs of the one-sided functions + those a drafter flagged, for the reviewer (one file)
    if diff:
        run([S + '/oldbuild', d])
        env = dict(os.environ, FWDIFF_SEM='1')
        p = subprocess.run([S + '/fwdiff', m, 'src/' + d] + [n for n, _ in diff], cwd=reidx.ROOT, env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        open(os.path.join(out, 'diffs.md'), 'w').write(p.stdout)
        run([S + '/psp', 'make', '-s', '-C', 'src/' + d, 'clean'])
    print('\n'.join(rep[:12]))
    print('... full report: %s' % os.path.relpath(os.path.join(out, 'report.md'), reidx.ROOT))
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
