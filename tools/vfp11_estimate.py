#!/usr/bin/env python3
"""Estimate the ARM11 cycles of straight-line functions from compiler output.

This is an ESTIMATE from published timings, not a measurement. It walks one function's
instructions once, in order, issuing at most one a cycle, and holds an instruction until
the registers it reads are ready. It assumes every load hits the data cache, ignores
branches (a loop body is counted once) and ignores interlocks between the integer and
floating-point sides other than register dependences.

VFP11 figures (issue cycles, latency), from GCC's scheduler description of the unit
(gcc/config/arm/vfp11.md) and the VFP11 Technical Reference Manual, ARM DDI 0274:
  add, subtract, convert, single multiply, single multiply-accumulate   1, 8
  double multiply, double multiply-accumulate                           2, 9
  copy, negate, absolute, compare                                       1, 4
  single divide, square root   15, 19      double divide, square root   29, 33
  load                          1, 4       store                        1, -

With --loops it prints the steady cost of one pass of each innermost loop instead.
Integer multiplies are taken as 2 issue cycles, 3 latency (4 for 64-bit results).

usage: vfp11_estimate.py [--loops] file.s [function ...]
"""
import re
import sys


def regs(tok):
    """Physical single-register numbers behind an operand, or a core register name."""
    tok = tok.strip('{}[]!, ')
    m = re.fullmatch(r's(\d+)', tok)
    if m:
        return [int(m[1])]
    m = re.fullmatch(r'd(\d+)', tok)
    if m:
        return [2 * int(m[1]), 2 * int(m[1]) + 1]
    if re.fullmatch(r'r\d+|sp|lr|ip|fp|r1[0-5]', tok):
        return [tok]
    return []


def timing(op):
    dbl = '.f64' in op
    base = op.split('.')[0]
    if base in ('vadd', 'vsub', 'vcvt', 'vcvtr'):
        return 1, 8, 'mac'
    if base in ('vmul', 'vnmul', 'vmla', 'vmls', 'vnmla', 'vnmls'):
        return (2, 9, 'mac') if dbl else (1, 8, 'mac')
    if base in ('vdiv', 'vsqrt'):
        return (29, 33, 'ds') if dbl else (15, 19, 'ds')
    if base in ('vneg', 'vabs', 'vcmp', 'vcmpe') or (base == 'vmov' and '.f' in op):
        return 1, 4, 'mac'
    if base in ('vldr', 'vmov'):
        return 1, 4, 'ls'
    if base.startswith(('vldm', 'vpop')):
        return 1, 4, 'lsm'
    if base.startswith(('vstm', 'vpush')):
        return 1, 1, 'lsm'
    if base == 'vstr':
        return 1, 1, 'ls'
    if base.startswith(('smull', 'smlal', 'umull')):
        return 3, 5, 'mul'
    if base.startswith(('mul', 'mla', 'smla', 'smul')):
        return 2, 3, 'mul'
    if base in ('ldr', 'ldrb', 'ldrh', 'ldrsh', 'ldrsb'):
        return 1, 3, 'ls'
    return 1, 1, 'int'


def functions(path):
    name, body = None, []
    for line in open(path):
        m = re.match(r'([A-Za-z_]\w*):', line)
        if m:
            name, body = m[1], []
            continue
        if re.match(r'\s*\.size\s', line) and name:
            yield name, body
            name = None
            continue
        t = re.sub(r'[@;].*', '', line).strip()
        if name and t and not t.startswith('.') and not t.endswith(':'):
            body.append(t)


def estimate(body):
    ready, unit = {}, {}
    cycle, last, counts = 0, 0, {}
    for ins in body:
        parts = ins.split(None, 1)
        op, args = parts[0], (parts[1] if len(parts) > 1 else '')
        issue, lat, u = timing(op)
        base = op.split('.')[0]
        ops = [a for a in re.split(r'[,\s]+', args) if a]
        store = base in ('vstr', 'str', 'strb', 'strh', 'push', 'vpush') or base.startswith(('stm', 'vstm', 'vcmp', 'cmp', 'b'))
        lists = re.search(r'\{(.*)\}', args)
        nlist = 0
        if lists:
            for a in lists[1].split(','):
                r = re.fullmatch(r'\s*([sd])(\d+)-[sd](\d+)\s*', a)
                nlist += (int(r[3]) - int(r[2]) + 1) if r else 1
            issue = max(1, (nlist + 1) // 2 if base.startswith('v') and 's' in lists[1] else nlist)
        reads, writes = [], []
        for i, a in enumerate(ops):
            rr = regs(a)
            if i == 0 and not store and not a.startswith('['):
                writes += rr
                if base in ('vmla', 'vmls', 'vnmla', 'vnmls'):
                    reads += rr
            else:
                reads += rr
        t = max([cycle] + [ready.get(r, 0) for r in reads] + [unit.get(u, 0)])
        unit[u] = t + issue
        for r in writes:
            ready[r] = t + lat
        cycle = t + 1 if u != 'int' else t + issue
        last = max(last, t + lat)
        counts[base + ('.d' if '.f64' in op else '')] = counts.get(base + ('.d' if '.f64' in op else ''), 0) + 1
    return cycle, last, counts


def loops(path, want):
    name, labels, body = None, {}, []
    for line in open(path):
        m = re.match(r'([.A-Za-z_][\w.$]*):', line)
        if m and not m[1].startswith('.'):
            name, labels, body = m[1], {}, []
            continue
        if m:
            labels[m[1]] = len(body)
            continue
        t = re.sub(r'[@;].*', '', line).strip()
        if not name or not t or t.startswith('.'):
            continue
        body.append(t)
        b = re.match(r'b(?:eq|ne|lt|gt|le|ge|lo|hi|ls|hs|mi|pl)?\s+(\S+)$', t)
        if b and b[1] in labels and (not want or name in want):
            part = body[labels[b[1]]:]
            if any(re.match(r'b', x) for x in part[:-1]):
                continue
            per = (estimate(part * 6)[0] - estimate(part * 2)[0]) / 4
            print('%-32s loop %-10s %3d instr %6.1f cycles a pass' % (name, b[1], len(part), per))


def main():
    if '--loops' in sys.argv:
        sys.argv.remove('--loops')
        return loops(sys.argv[1], sys.argv[2:])
    want = sys.argv[2:]
    for name, body in functions(sys.argv[1]):
        if want and name not in want:
            continue
        issue, done, c = estimate(body)
        fp = {k: v for k, v in sorted(c.items()) if k.startswith('v') and k not in ('vldr', 'vstr', 'vpush', 'vpop', 'vldmia', 'vstmia')}
        print('%-40s %5d instr %6d cycles  %s' % (name, len(body), issue, fp))


if __name__ == '__main__':
    main()
