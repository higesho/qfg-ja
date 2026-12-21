# LZEXE 0.91 で縮めた EXE を元の MZ に戻す（QG2 の SCIV.EXE）
#   python -I tools/unlzexe.py IN OUT
import sys, struct


def unpack(b):
    h = list(struct.unpack_from('<14H', b, 0))
    if b[0x1c:0x20] != b'LZ91':
        raise ValueError('not LZEXE 0.91')
    hdr = h[4] * 16
    cs, ip = h[11], h[10]
    up = hdr + cs * 16                       # 展開の部分（CS:0 に見出し）
    o_ip, o_cs, o_sp, o_ss, csize, inc, usize, chk = struct.unpack_from('<8H', b, up)
    src = hdr + (cs - csize) * 16            # 縮めたデータの頭
    out = bytearray()
    p = src
    bits = b[p] | (b[p + 1] << 8); p += 2; cnt = 16

    def getbit():          # UNLZEXE と同じく、16 ビット使い切ったらすぐ次の語を読む
        nonlocal bits, cnt, p
        v = bits & 1
        cnt -= 1
        if cnt == 0:
            bits = b[p] | (b[p + 1] << 8); p += 2; cnt = 16
        else:
            bits >>= 1
        return v

    while True:
        if getbit():
            out.append(b[p]); p += 1; continue
        if not getbit():
            ln = getbit() << 1; ln |= getbit(); ln += 2
            span = b[p] - 0x100; p += 1
        else:
            lo = b[p]; hi = b[p + 1]; p += 2
            span = (lo | ((hi & 0xf8) << 5) | 0xe000) - 0x10000
            ln = hi & 7
            if ln == 0:
                ln = b[p]; p += 1
                if ln == 0: break
                if ln == 1: continue
                ln += 1
            else:
                ln += 2
        for _ in range(ln):
            out.append(out[span])
    # 再配置表（展開の部分の +0x158）
    q = up + 0x158
    rel = []
    seg = 0; off = 0
    while True:
        s = b[q]; q += 1
        if s == 0:
            s = b[q] | (b[q + 1] << 8); q += 2
            if s == 0:
                seg += 0x0fff; continue
            if s == 1:
                break
        off += s
        seg += (off & ~0x0f) >> 4
        off &= 0x0f
        rel.append((off, seg))
    # 新しい MZ
    nh = 0x1c + 4 * len(rel)
    nh = (nh + 0x1ff) & ~0x1ff
    img = bytes(out)
    tot = nh + len(img)
    hd = bytearray(nh)
    mem_min = h[5] + inc if False else h[5]
    struct.pack_into('<14H', hd, 0, 0x5a4d, tot % 512, (tot + 511) // 512, len(rel), nh // 16,
                     h[5], h[6], o_ss, o_sp, 0, o_ip, o_cs, 0x1c, 0)
    for i, (o, s) in enumerate(rel):
        struct.pack_into('<HH', hd, 0x1c + 4 * i, o, s)
    return bytes(hd) + img, nh


if __name__ == '__main__':
    b = open(sys.argv[1], 'rb').read()
    o, nh = unpack(b)
    open(sys.argv[2], 'wb').write(o)
    print('image', len(o) - nh, 'header', nh)
