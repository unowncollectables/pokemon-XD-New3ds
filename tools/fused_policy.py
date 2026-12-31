#!/usr/bin/env python3
"""Per-file choice of exact or fast fused math, from fused_policy.tsv.

  fused_policy.py check DECOMP   every fused use in the checkout is covered, counts match
  fused_policy.py cmake          set_source_files_properties lines (XD_SRC = the src folder)
  fused_policy.py make           GNU make target-specific flags for objects named after sources
"""
import collections
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
USE = re.compile(r'\b(?:GC_FUSED|GC_MADD|GC_MADDR|GC_MSUB|GC_MSUBR|GC_MADD_TO|GC_MSUB_FROM)\(')
FLAGS = {
    'exact': ['XD_FUSED_MODE=1'],
    'same': ['XD_FUSED_MODE=1', 'XD_FUSED_PLAIN_DOUBLE=1'],
    'same+exact': ['XD_FUSED_MODE=1', 'XD_FUSED_PLAIN_DOUBLE=1'],
    'fast': ['XD_FUSED_MODE=2'],
    'same+fast': ['XD_FUSED_MODE=2'],
}


def load():
    rows = collections.OrderedDict()
    for n, line in enumerate(open(os.path.join(HERE, 'fused_policy.tsv')), 1):
        if line.startswith('#') or not line.strip():
            continue
        f = line.rstrip('\n').split('\t')
        if len(f) != 5 or f[1] not in FLAGS or f[0] in rows:
            sys.exit('fused_policy.tsv line %d is not usable' % n)
        rows[f[0]] = (f[1], int(f[2]), f[3], f[4])
    return rows


def scan(root):
    """(file, line, uses) for every line that uses a fused macro, the defining header aside."""
    out = []
    for top in ('src', 'extern', 'include'):
        for d, _, names in os.walk(os.path.join(root, top)):
            for name in names:
                if not name.endswith(('.c', '.cpp', '.h', '.inc')) or name == 'gc_fused.h':
                    continue
                p = os.path.join(d, name)
                for n, line in enumerate(open(p, encoding='utf-8', errors='replace'), 1):
                    u = len(USE.findall(line))
                    if u:
                        r = os.path.relpath(p, root).replace(os.sep, '/')
                        out.append((r[4:] if r.startswith('src/') else r, n, u))
    return out


def check(root):
    rows, seen, lines = load(), collections.Counter(), 0
    for f, _, u in scan(root):
        seen[f] += u
        lines += 1
    bad = 0
    for f in sorted(set(rows) | set(seen)):
        want = rows[f][1] if f in rows else None
        if want != seen.get(f, 0):
            bad += 1
            print('%s: %s uses found, table says %s' % (f, seen.get(f, 0), want))
    by = collections.Counter()
    for f, u in seen.items():
        if f in rows:
            by[rows[f][0]] += u
    print('%d lines, %d uses, %d files; by mode: %s' % (lines, sum(seen.values()), len(seen), dict(by)))
    print('FAIL' if bad else 'PASS')
    return bad != 0


def main():
    cmd = sys.argv[1] if len(sys.argv) > 1 else ''
    if cmd == 'check' and len(sys.argv) == 3:
        sys.exit(check(sys.argv[2]))
    if cmd == 'cmake':
        for f, r in load().items():
            print('set_property(SOURCE "${XD_SRC}/%s" APPEND PROPERTY COMPILE_DEFINITIONS %s)' % (f, ' '.join(FLAGS[r[0]])))
        return
    if cmd == 'make':
        for f, r in load().items():
            print('%%/%s.o: CPPFLAGS += %s' % (os.path.splitext(f)[0], ' '.join('-D' + x for x in FLAGS[r[0]])))
        return
    sys.exit(__doc__)


if __name__ == '__main__':
    main()
