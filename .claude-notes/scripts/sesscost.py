#!/usr/bin/env python3
"""sesscost [runs-dir | run.json | session.jsonl | session-id ...]: token use per Claude Code session.

runs-dir: a pipeline runs directory (.claude-notes/pipeline/<m>/runs): every *.json made by `claude -p
--output-format json` (cost, turns, time) plus its transcript (API calls, tokens by kind, per model).
session.jsonl / session id: a transcript (subagent transcripts under <id>/subagents/ are added as extra rows).
Tokens: in = uncached input, cr = cache read, cw = cache write, out = output (cache reads are what dominates).
"""
import collections, glob, json, os, sys

PROJ = os.path.expanduser('~/.claude/projects')
KEYS = ('input_tokens', 'cache_read_input_tokens', 'cache_creation_input_tokens', 'output_tokens')


def transcript(sid):
    g = glob.glob('%s/*/%s.jsonl' % (PROJ, sid))
    return g[0] if g else None


def usage(path):
    seen = {}
    for l in open(path, errors='replace'):
        try:
            e = json.loads(l)
        except ValueError:
            continue
        m = e.get('message') or {}
        if e.get('type') == 'assistant' and isinstance(m, dict) and 'usage' in m:
            seen[m.get('id') or len(seen)] = (m['usage'], m.get('model'))
    t = collections.Counter()
    models = collections.Counter()
    for u, mo in seen.values():
        for k in KEYS:
            t[k] += u.get(k, 0) or 0
        models[(mo or '?').replace('claude-', '')] += 1
    return len(seen), t, models


def fmt(n):
    return '%.1fM' % (n / 1e6) if n >= 1e6 else '%.0fk' % (n / 1e3) if n >= 1e3 else str(n)


def main():
    args = sys.argv[1:] or sys.exit(__doc__)
    rows = []  # (name, calls, Counter, models, cost, turns, secs)
    for a in args:
        if os.path.isdir(a):
            items = sorted(glob.glob(a + '/*.json'), key=os.path.getmtime)
        else:
            items = [a]
        for it in items:
            cost = turns = secs = None
            name = os.path.basename(it)
            if it.endswith('.json'):
                j = json.load(open(it))
                cost, turns, secs = j.get('total_cost_usd'), j.get('num_turns'), (j.get('duration_ms') or 0) / 1000
                tp = transcript(j.get('session_id', ''))
                name = name[:-5]
            elif it.endswith('.jsonl'):
                tp = it
            else:
                tp = transcript(it)
            if tp:
                n, t, mo = usage(tp)
                rows.append((name, n, t, mo, cost, turns, secs))
                sub = os.path.join(tp[:-6], 'subagents')
                for sp in sorted(glob.glob(sub + '/*.jsonl')):
                    n, t, mo = usage(sp)
                    rows.append(('  ' + os.path.basename(sp)[:-6], n, t, mo, None, None, None))
            else:
                rows.append((name + ' (no transcript)', 0, collections.Counter(), {}, cost, turns, secs))
    print('%-28s %5s %7s %7s %7s %6s %7s %5s %6s  %s' % ('session', 'calls', 'in', 'cr', 'cw', 'out', 'cost$', 'turns', 'secs',
                                                       'models'))
    tot = collections.Counter()
    tcost = 0
    for name, n, t, mo, cost, turns, secs in rows:
        print('%-28s %5d %7s %7s %7s %6s %7s %5s %6s  %s' % (
            name[:28], n, fmt(t['input_tokens']), fmt(t['cache_read_input_tokens']),
            fmt(t['cache_creation_input_tokens']), fmt(t['output_tokens']),
            '%.2f' % cost if cost is not None else '-', turns if turns is not None else '-',
            '%.0f' % secs if secs else '-', ' '.join('%s:%d' % kv for kv in mo.items())))
        tot.update(t)
        tot['calls'] += n
        tcost += cost or 0
    print('%-28s %5d %7s %7s %7s %6s %7.2f' % ('TOTAL', tot['calls'], fmt(tot['input_tokens']),
                                             fmt(tot['cache_read_input_tokens']),
                                             fmt(tot['cache_creation_input_tokens']), fmt(tot['output_tokens']), tcost))


if __name__ == '__main__':
    main()
