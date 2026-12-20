# SCI リソースの読み書き（SCI0 / SCI1 / SCI1.1）
#   python -I tools/sci.py list GAMEDIR            リソースの一覧
#   python -I tools/sci.py dump GAMEDIR TYPE NUM OUT
import sys, os, struct

TYPES11 = {0x80: 'view', 0x81: 'pic', 0x82: 'script', 0x83: 'text', 0x84: 'sound', 0x85: 'memory', 0x86: 'vocab',
           0x87: 'font', 0x88: 'cursor', 0x89: 'patch', 0x8a: 'bitmap', 0x8b: 'palette', 0x8c: 'cdaudio',
           0x8d: 'audio', 0x8e: 'sync', 0x8f: 'message', 0x90: 'map', 0x91: 'heap', 0x92: 'audio36',
           0x93: 'sync36', 0x94: 'xlate'}
EXT = {'view': 'V56', 'pic': 'P56', 'script': 'SCR', 'text': 'TEX', 'sound': 'SND', 'vocab': 'VOC', 'font': 'FON',
       'cursor': 'CUR', 'patch': 'PAT', 'palette': 'PAL', 'message': 'MSG', 'map': 'MAP', 'heap': 'HEP', 'sync': 'SYN'}


class BitReader:
    def __init__(self, d):
        self.d = d; self.p = 0; self.bits = 0; self.n = 0

    def get(self, k):            # LSB first
        while self.n < k:
            b = self.d[self.p] if self.p < len(self.d) else 0
            self.p += 1
            self.bits |= b << self.n; self.n += 8
        v = self.bits & ((1 << k) - 1)
        self.bits >>= k; self.n -= k
        return v


# --- PKWARE DCL explode（SCI1.1 の圧縮 18/19/20）
def _tree(lens):
    # 長さ表から復号表（コード, 長さ）→ 値。DCL は「ビット反転した」符号を LSB から読む
    codes = {}
    code = 0
    for ln in range(1, 17):
        for i, l in enumerate(lens):
            if l == ln:
                rev = int('{:0{w}b}'.format(code, w=ln)[::-1], 2)
                codes[(ln, rev)] = i
                code += 1
        code <<= 1
    return codes


def _expand(spec):
    out = []
    for b in spec:
        out += [(b & 0x0f) + 1] * ((b >> 4) + 1)
    return out

# 長さ・距離の符号（ScummVM の decompressor.cpp と同じ表）
_LEN_BITS = [3, 2, 3, 3, 4, 4, 4, 5, 5, 5, 5, 6, 6, 6, 7, 7]
_LEN_CODE = [5, 3, 1, 6, 10, 2, 12, 20, 4, 24, 8, 48, 16, 32, 64, 0]
_LEN_EXTRA = [0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8]
_LEN_BASE = [2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 16, 24, 40, 72, 136, 264]
_DIST_BITS = [2, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7,
              7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8]
_DIST_CODE = [0x03, 0x0D, 0x05, 0x19, 0x09, 0x11, 0x01, 0x3E, 0x1E, 0x2E, 0x0E, 0x36, 0x16, 0x26, 0x06, 0x3A,
              0x1A, 0x2A, 0x0A, 0x32, 0x12, 0x22, 0x42, 0x02, 0x7C, 0x3C, 0x5C, 0x1C, 0x6C, 0x2C, 0x4C, 0x0C,
              0x74, 0x34, 0x54, 0x14, 0x64, 0x24, 0x44, 0x04, 0x78, 0x38, 0x58, 0x18, 0x68, 0x28, 0x48, 0x08,
              0xF0, 0x70, 0xB0, 0x30, 0xD0, 0x50, 0x90, 0x10, 0xE0, 0x60, 0xA0, 0x20, 0xC0, 0x40, 0x80, 0x00]


def _mk(codes, bits):
    t = {}
    for i, (c, b) in enumerate(zip(codes, bits)):
        t[(b, c)] = i
    return t

_LEN_T = _mk(_LEN_CODE, _LEN_BITS)
_DIST_T = _mk(_DIST_CODE, _DIST_BITS)


def _read_code(br, table, maxbits=8):
    v = 0
    for n in range(1, maxbits + 1):
        v |= br.get(1) << (n - 1)
        if (n, v) in table:
            return table[(n, v)]
    raise ValueError('bad DCL code')


def dcl_explode(data, outlen):
    br = BitReader(data)
    mode = br.get(8)
    dictbits = br.get(8)
    if mode != 0:
        raise ValueError('DCL ascii mode not supported')
    out = bytearray()
    while len(out) < outlen:
        if br.get(1):
            li = _read_code(br, _LEN_T)
            ln = _LEN_BASE[li] + (br.get(_LEN_EXTRA[li]) if _LEN_EXTRA[li] else 0)
            if ln == 519:
                break
            di = _read_code(br, _DIST_T)
            if ln == 2:
                dist = (di << 2) | br.get(2)
            else:
                dist = (di << dictbits) | br.get(dictbits)
            dist += 1
            for _ in range(ln):
                out.append(out[-dist])
        else:
            out.append(br.get(8))
    return bytes(out[:outlen])


# --- SCI0 LZW（方式 1）と SCI1 の LZW1（方式 2）・HUFFMAN は必要になったら足す
def lzw_sci0(data, outlen):
    br = BitReader(data)
    out = bytearray()
    numbits = 9; curtoken = 0x102; endtoken = 0x1ff
    tokens = [0] * 4096; tlen = [0] * 4096
    while len(out) < outlen:
        tok = br.get(numbits)
        if tok == 0x101:
            break
        if tok == 0x100:
            numbits = 9; endtoken = 0x1ff; curtoken = 0x102
            continue
        start = len(out)
        if tok > 0xff:
            if tok >= curtoken:
                raise ValueError('bad lzw token')
            p = tokens[tok]; l = tlen[tok] + 1
            for i in range(l):
                out.append(out[p + i])
        else:
            out.append(tok)
        if curtoken > endtoken and numbits < 12:
            numbits += 1; endtoken = (endtoken << 1) + 1
        if curtoken <= endtoken:
            tokens[curtoken] = start; tlen[curtoken] = len(out) - start
            curtoken += 1
    return bytes(out[:outlen])


def huffman(data, outlen):
    n = data[0]
    term = data[1]
    nodes = data[2:2 + n * 2]
    br_d = data[2 + n * 2:]
    # MSB first
    pos = [0, 0]
    def bit():
        b = (br_d[pos[0]] >> (7 - pos[1])) & 1 if pos[0] < len(br_d) else 0
        pos[1] += 1
        if pos[1] == 8: pos[1] = 0; pos[0] += 1
        return b
    def getc():
        idx = 0
        while True:
            v = nodes[idx * 2]; nxt = nodes[idx * 2 + 1]
            if nxt == 0:
                return v, False
            if bit():
                o = nxt & 0x0f
                if o == 0:
                    b = 0
                    for _ in range(8): b = (b << 1) | bit()
                    return b | 0x100, True
                idx += o
            else:
                idx += nxt >> 4
    out = bytearray()
    while len(out) < outlen:
        c, lit = getc()
        if c & 0x100: out.append(c & 0xff); continue
        if c == term: break
        out.append(c)
    return bytes(out)


def lzw1(data, outlen):
    # SCI1 方式 2（LZW, MSB first, 9-12 bit）。ScummVM DecompressorLZW::unpackLZW1
    out = bytearray()
    bp = [0]
    def get(n):
        v = 0
        for _ in range(n):
            byte = data[bp[0] >> 3] if (bp[0] >> 3) < len(data) else 0
            v = (v << 1) | ((byte >> (7 - (bp[0] & 7))) & 1)
            bp[0] += 1
        return v
    stak = []
    lastchar = 0; lastbits = 0
    numbits = 9; endtoken = 0x1ff; curtoken = 0x102
    tokenlist = [0] * 4096; tokenlengthlist = [0] * 4096
    # 辞書は (prefix, char)
    pref = [0] * 4096; chars = [0] * 4096
    decrypt = 0
    prev = -1
    while len(out) < outlen:
        tok = get(numbits)
        if tok == 0x101: break
        if tok == 0x100:
            numbits = 9; endtoken = 0x1ff; curtoken = 0x102; prev = -1
            continue
        if prev == -1:
            out.append(tok & 0xff); lastchar = tok; prev = tok
            continue
        if tok >= curtoken:
            # KwKwK
            s = []
            t = prev
            while t > 0xff: s.append(chars[t]); t = pref[t]
            s.append(t)
            s = s[::-1]
            s.append(s[0])
        else:
            s = []
            t = tok
            while t > 0xff: s.append(chars[t]); t = pref[t]
            s.append(t)
            s = s[::-1]
        out += bytes(s)
        if curtoken <= 0xfff:
            pref[curtoken] = prev; chars[curtoken] = s[0]
            curtoken += 1
            if curtoken > endtoken and numbits < 12:
                numbits += 1; endtoken = (endtoken << 1) | 1
        prev = tok
    return bytes(out[:outlen])


def decompress(method, data, outlen):
    if method == 0: return data[:outlen]
    if method in (18, 19, 20):
        import blast
        return bytes(blast.explode(data))[:outlen]
    if method == 1: return lzw_sci0(data, outlen)
    if method == 2: return huffman(data, outlen)
    if method == 3: return lzw1(data, outlen)   # SCI1 は 1=LZW, 2=LZW1 などで番号が違うので呼び出し側で直す
    raise ValueError('compression %d' % method)


class Game:
    """SCI1.1 の RESOURCE.MAP / RESOURCE.000 とパッチファイル"""
    def __init__(self, d, mapname='RESOURCE.MAP'):
        self.dir = d
        self.map = open(os.path.join(d, mapname), 'rb').read()
        self.entries = {}       # (type, num) -> (vol, off)
        self.parse_map11()

    def parse_map11(self):
        m = self.map
        hdr = []
        p = 0
        while m[p] != 0xff:
            t, o = m[p], struct.unpack_from('<H', m, p + 1)[0]
            hdr.append((t, o)); p += 3
        end = struct.unpack_from('<H', m, p + 1)[0]
        hdr.append((0xff, end))
        # 項目の大きさ: 全部の型で 6 で割り切れれば 6（SCI1 後期の 4 バイト位置）、そうでなければ 5（SCI1.1 の 3 バイト x2）
        self.map_6 = all((hdr[i + 1][1] - hdr[i][1]) % 6 == 0 for i in range(len(hdr) - 1))
        self.order = []
        for i in range(len(hdr) - 1):
            t, o = hdr[i]; e = hdr[i + 1][1]
            step = 6 if (e - o) % 6 == 0 and self.map_6 else 5
            for q in range(o, e, step):
                num = struct.unpack_from('<H', m, q)[0]
                if step == 6:
                    v = struct.unpack_from('<I', m, q + 2)[0]
                    self.entries[(t, num)] = (v >> 28, v & 0x0fffffff)
                else:
                    v = m[q + 2] | (m[q + 3] << 8) | (m[q + 4] << 16)
                    self.entries[(t, num)] = (0, v * 2)
                self.order.append((t, num))

    def vol(self, v):
        n = os.path.join(self.dir, 'RESOURCE.%03d' % v)
        if not os.path.exists(n): n = os.path.join(self.dir, 'resource.%03d' % v)
        return n

    def raw(self, t, num):
        v, off = self.entries[(t, num)]
        with open(self.vol(v), 'rb') as f:
            f.seek(off)
            h = f.read(9)
            rt, rn, psz, usz, meth = struct.unpack('<BHHHH', h)
            data = f.read(psz)
        return rt, rn, psz, usz, meth, data

    def get(self, t, num, patches=True):
        if patches:
            pf = self.patch_file(t, num)
            if pf:
                d = open(pf, 'rb').read()
                # パッチファイル: u8 type, u8 ヘッダの長さ（追加分）, 中身
                return d[2 + d[1]:]
        rt, rn, psz, usz, meth, data = self.raw(t, num)
        return decompress(meth, data, usz)

    def patch_file(self, t, num):
        name = TYPES11.get(t)
        ext = EXT.get(name)
        if not ext: return None
        for fn in os.listdir(self.dir):
            if fn.upper() == ('%d.%s' % (num, ext)):
                return os.path.join(self.dir, fn)
        return None

    def list(self, t):
        return sorted(n for (tt, n) in self.entries if tt == t)


if __name__ == '__main__':
    g = Game(sys.argv[2])
    if sys.argv[1] == 'list':
        from collections import Counter
        c = Counter(TYPES11.get(t, hex(t)) for (t, n) in g.entries)
        print(c)
        for t in sorted(set(t for t, n in g.entries)):
            print(TYPES11.get(t, hex(t)), g.list(t)[:40])
    elif sys.argv[1] == 'dump':
        t = [k for k, v in TYPES11.items() if v == sys.argv[3]][0]
        d = g.get(t, int(sys.argv[4]))
        open(sys.argv[5], 'wb').write(d)
        print(len(d))
