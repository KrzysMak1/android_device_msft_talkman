#!/usr/bin/env python3
"""MAINTAINER TOOL: write a patcher module from a pristine Clark file and the file we ship.

Not used when you extract (extract_all.py only imports the generated modules). It needs both
the pristine and the shipped file, so only the maintainers can run it; the generated module
contains no pristine bytes, only a recipe (see engine.py):

    python3 -I make_patch.py PRISTINE SHIPPED TARGET_PATH DOC.txt OUT.py

The recipe is found greedily: long runs equal to the pristine file become 'C' copies, runs of
32-bit words that are equal or moved by a constant (a section shifted by the new program header
table) become 'W' ops, everything else is a literal 'L'. The tool refuses a recipe in which
any single literal run is longer than 256 bytes, so a large rewrite of proprietary content can
never end up in the repository by accident.
"""
import collections
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import engine  # noqa: E402

WINDOW = 12
MAX_LITERAL_RUN = 256
U = struct.Struct('<I')


def encode(a, b, shifts=(0x1000,), min_word=0x100):
    idx = collections.defaultdict(list)
    for i in range(len(a) - WINDOW + 1):
        idx[a[i:i + WINDOW]].append(i)
    widx = collections.defaultdict(list)
    for i in range(0, len(a) - 3, 4):
        widx[U.unpack_from(a, i)[0]].append(i)
    ops, lit, i, exp = [], bytearray(), 0, 0

    def flush():
        nonlocal lit
        if lit:
            ops.append(('L', bytes(lit).hex()))
            lit = bytearray()

    def exact(i):
        c = idx.get(b[i:i + WINDOW]) if i + WINDOW <= len(b) else None
        if not c:
            return None
        best_len, best = 0, None
        for s in c[:50]:
            n = WINDOW
            while i + n < len(b) and s + n < len(a) and a[s + n] == b[i + n]:
                n += 1
            score = n + (0.5 if s == exp else 0)
            if score > best_len:
                best_len, best = score, (s, n)
        return best

    def word_kind(x, y, k):
        if x == y:
            return 'c'
        if x != 0 and (x + k) & 0xffffffff == y:
            return 'k'
        return 'l'

    def words(i):
        if i + 16 > len(b):
            return None
        best = None
        for k in shifts:
            for j in range(4):
                ow = U.unpack_from(b, i + 4 * j)[0]
                if ow < min_word:
                    continue
                for want in (ow, (ow - k) & 0xffffffff):
                    for sp in widx.get(want, [])[:30]:
                        s = sp - 4 * j
                        if s < 0 or s + 16 > len(a):
                            continue
                        kinds = ''.join(word_kind(U.unpack_from(a, s + 4 * t)[0],
                                                  U.unpack_from(b, i + 4 * t)[0], k) for t in range(4))
                        score = 4 - kinds.count('l')
                        if score >= 3 and (best is None or score > best[0]):
                            best = (score, s, k)
        if not best:
            return None
        _, s, k = best
        kinds, n = '', 0
        while i + 4 * (n + 1) <= len(b) and s + 4 * (n + 1) <= len(a):
            kinds += word_kind(U.unpack_from(a, s + 4 * n)[0], U.unpack_from(b, i + 4 * n)[0], k)
            n += 1
            if kinds[-4:] == 'llll' or kinds[-8:] == 'cccccccc':
                break
        return s, k, kinds.rstrip('cl')

    while i < len(b):
        e = exact(i)
        if e and e[1] >= 24:
            flush()
            ops.append(('C', e[0], e[1]))
            i, exp = i + e[1], e[0] + e[1]
            continue
        w = words(i)
        if w and len(w[2]) >= 4 and (not e or len(w[2]) * 4 > e[1]):
            s, k, kinds = w
            flush()
            lits = b''.join(b[i + 4 * t:i + 4 * t + 4] for t, c in enumerate(kinds) if c == 'l')
            ops.append(('W', s, k, kinds, lits.hex()))
            i, exp = i + 4 * len(kinds), s + 4 * len(kinds)
            continue
        if e:
            flush()
            ops.append(('C', e[0], e[1]))
            i, exp = i + e[1], e[0] + e[1]
            continue
        lit.append(b[i])
        i += 1
    flush()
    return ops


def literal_runs(ops):
    runs = []
    for op in ops:
        if op[0] == 'L':
            runs.append(len(op[1]) // 2)
        elif op[0] == 'W':
            run = 0
            for c in op[3]:
                if c == 'l':
                    run += 4
                else:
                    if run:
                        runs.append(run)
                    run = 0
            if run:
                runs.append(run)
    return runs


def section_table(b):
    h = struct.unpack_from('<16sHHIIIIIHHHHHH', b)
    sh = [struct.unpack_from('<10I', b, h[6] + i * h[11]) for i in range(h[12])]
    names = b[sh[h[13]][4]:]
    out = [(s[4], s[4] + s[5], bytes(names[s[0]:]).split(b'\0')[0].decode()) for s in sh if s[1] != 8 and s[5]]
    out.append((0, 52 + 32 * h[10], 'ELF header + program headers'))
    out.append((h[6], h[6] + h[11] * h[12], 'section headers'))
    return out


def label_at(table, off):
    best = None
    for lo, hi, name in table:
        if lo <= off < hi and (best is None or hi - lo < best[1] - best[0]):
            best = (lo, hi, name)
    return best[2] if best else 'new segment (code/tables added by the camera work)'


def render(ops, b, per_line=1):
    table = section_table(b)
    lines, pos, last = [], 0, None
    for op in ops:
        lab = label_at(table, pos)
        if lab != last:
            lines.append(' # --- output offset 0x%x: %s' % (pos, lab))
            last = lab
        lines.append(' ' + repr(op) + ',')
        pos += op[2] if op[0] == 'C' else (len(op[1]) // 2 if op[0] == 'L' else 4 * len(op[3]))
    return '\n'.join(lines)


TEMPLATE = '''#!/usr/bin/env python3
"""%(doc)s

Generated by patchers/make_patch.py. Input: the pristine Clark file; output: the shipped file.
Recipe op kinds are described in engine.py. Literal bytes are only new ELF tables (offsets,
indices, short symbol names), our own helper/trampoline code and instruction/pointer edits.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import engine  # noqa: E402

TARGET = %(target)r
SRC_SHA256 = %(src)r   # pristine Clark (TheMuppets/proprietary_vendor_motorola e7d7ee73)
DST_SHA256 = %(dst)r   # sha256-manifest.txt, group camera-modified
SIZE = %(size)d

OPS = [
%(ops)s
]


def patch(data):
    return engine.checked(data, SRC_SHA256, DST_SHA256, lambda d: engine.apply_ops(d, OPS))


if __name__ == '__main__':
    sys.exit(engine.main(patch))
'''


def main(argv):
    src_p, dst_p, target, doc_p, out_p = argv
    a, b = open(src_p, 'rb').read(), open(dst_p, 'rb').read()
    ops = encode(a, b)
    assert engine.apply_ops(a, ops) == b
    runs = literal_runs(ops)
    if max(runs) > MAX_LITERAL_RUN:
        raise SystemExit('refusing: literal run of %d bytes (limit %d)' % (max(runs), MAX_LITERAL_RUN))
    doc = open(doc_p).read().strip().replace('"""', "'''")
    text = TEMPLATE % dict(doc=doc, target=target, src=engine.sha256(a), dst=engine.sha256(b), size=len(b),
                           ops=render(ops, b))
    with open(out_p, 'w') as f:
        f.write(text)
    print('%s: %d ops, %d literal bytes, longest literal run %d' % (os.path.basename(out_p), len(ops), sum(runs), max(runs)))


if __name__ == '__main__':
    main(sys.argv[1:])
