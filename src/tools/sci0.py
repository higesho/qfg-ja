# SCI0（QG2）のスクリプトと TEXT を読む
#   python -I tools/sci0.py stats GAMEDIR
#   python -I tools/sci0.py refs GAMEDIR NUM        スクリプトの文字列と参照
import sys, os, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sci

# 命令の引数（ScummVM の g_sci_opcode_formats と同じ）。'v' は命令の下位ビットが 1 なら 1 バイト、0 なら 2 バイト。
# 'b' は 1 バイト。'r' は 'v' と同じ幅の相対位置（次の命令から）
_F = {0x17: 'r', 0x18: 'r', 0x19: 'r', 0x1a: 'v', 0x1c: 'v', 0x1f: 'v', 0x20: 'rb', 0x21: 'vb', 0x22: 'vb', 0x23: 'vvb',
      0x25: 'b', 0x28: 'v', 0x2a: 'b', 0x2b: 'vb', 0x2c: 'v', 0x2d: 'vv',
      0x31: 'v', 0x32: 'v', 0x33: 'v', 0x34: 'v', 0x35: 'v', 0x36: 'v', 0x37: 'v', 0x38: 'v', 0x39: 'r', 0x3a: 'r'}
BAD = {0x26, 0x27, 0x29, 0x2f, 0x3f}


def insn(d, p):
    """(op, 長さ, 引数の並び)"""
    op = d[p]; o = op >> 1; small = op & 1
    if o in BAD: raise ValueError('bad opcode %02x at %x' % (op, p))
    fmt = _F.get(o, 'v' if o >= 0x40 else '')
    q = p + 1; args = []
    for c in fmt:
        if c == 'b' or small:
            if q >= len(d): raise ValueError('eof')
            v = d[q]; q += 1
            if c == 'r' and v >= 0x80: v -= 0x100
        else:
            v = struct.unpack_from('<H' if c != 'r' else '<h', d, q)[0]; q += 2
        args.append(v)
    return op, q - p, args


def blocks(d):
    """[(型, 頭, 長さ)]（頭は見出しの位置、中身は頭 + 4 から）"""
    out = []; p = 0
    while p + 2 <= len(d):
        t = struct.unpack_from('<H', d, p)[0]
        if t == 0: break
        sz = struct.unpack_from('<H', d, p + 2)[0]
        if sz < 4: break
        out.append((t, p, sz)); p += sz
    return out


def strings(d):
    """文字列の塊の中の (位置, バイト列)"""
    out = []
    for t, p, sz in blocks(d):
        if t != 5: continue
        q = p + 4; e = p + sz
        while q < e:
            k = d.index(b'\0', q, e) if b'\0' in d[q:e] else e
            if k > q: out.append((q, d[q:k]))
            q = k + 1
    return out


def refs(d):
    """文字列の位置 -> [(種類, 位置)]。種類: 'lofs'（命令の引数の位置）, 'reloc'（再配置表が指す語の位置）"""
    strs = {o for o, s in strings(d)}
    r = {}
    for t, p, sz in blocks(d):
        if t == 2:
            q = p + 4; e = p + sz
            while q < e:
                try:
                    op, ln, a = insn(d, q)
                except ValueError:
                    break
                if (op >> 1) in (0x39, 0x3a):
                    tgt = (q + ln + a[0]) & 0xffff
                    r.setdefault(tgt, []).append(('lofs' if not (op & 1) else 'lofsb', q + 1))
                q += ln
        elif t == 8:
            n = struct.unpack_from('<H', d, p + 4)[0]
            for i in range(n):
                at = struct.unpack_from('<H', d, p + 6 + 2 * i)[0]
                if at + 2 <= len(d):
                    v = struct.unpack_from('<H', d, at)[0]
                    r.setdefault(v, []).append(('reloc', at))
    return {k: v for k, v in r.items() if k in strs}, r


if __name__ == '__main__':
    g = sci.Game0(sys.argv[2])
    if sys.argv[1] == 'stats':
        import re
        from collections import Counter
        tn = tc = 0
        for n in g.list(3):
            ss = [s for s in g.get(3, n).split(b'\0') if s]
            tn += len(ss); tc += sum(len(s) for s in ss)
        print('TEXT strings', tn, 'chars', tc)
        sn = sc = 0; noref = 0; kinds = Counter()
        for n in g.list(2):
            d = g.get(2, n)
            st = strings(d)
            rs, _ = refs(d)
            for o, s in st:
                if not re.search(rb'[A-Za-z]{2}', s): continue
                sn += 1; sc += len(s)
                if o not in rs: noref += 1
                for k, a in rs.get(o, []): kinds[k] += 1
        print('script strings', sn, 'chars', sc, 'no ref', noref, kinds)
    elif sys.argv[1] == 'refs':
        d = g.get(2, int(sys.argv[3]))
        print([(t, hex(p), sz) for t, p, sz in blocks(d)])
        rs, _ = refs(d)
        for o, s in strings(d):
            print('%04x %-40s %s' % (o, s[:40], rs.get(o)))
