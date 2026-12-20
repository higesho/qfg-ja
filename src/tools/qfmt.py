# 日本語の符号と字形（ほかの道具から import する）
#  符号: 2 バイト。1 バイト目 0x80-0xBF（字体の幅 0）、2 バイト目 0xC0-0xFF（字体の幅 JPW）。範囲が重ならないので、
#        インタプリタの幅の計算（字ごとに字体の幅を足す）はそのままで合う。字形は描く直前に DLL が字体の 2 バイト目の欄に書く。
#  英字（0x20-0x7E）も字体を作り直して送り 4 ドットの美咲半角にし、DOSBox の 2 倍出力では東雲 8x16 で描き直す。
import os, struct
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
T = lambda *p: os.path.join(ROOT, *p)

LEADS = list(range(0x80, 0xc0))
TRAILS = list(range(0xc0, 0x100))
JPW = 8
ASCW = 4
HALF_KIN = 4
KIN_HEAD = set('、。，．）」』！？ー…‥ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ・：；〉》】〕’”～〜')
KIN_TAIL = set('（「『〈《【〔‘“')
ALIAS = {'禱': '祷', '～': '〜', '－': '−', '—': '―', '‖': '∥', '♪': '♪'}


def bdf_unicode8(path):
    """美咲（ISO10646）: {文字: 8 バイト}"""
    g, cur, rows, bbx, asc = {}, None, None, None, 7
    for line in open(path, encoding='latin1'):
        t = line.split()
        if not t: continue
        if t[0] == 'FONT_ASCENT': asc = int(t[1])
        elif t[0] == 'ENCODING': cur = int(t[1])
        elif t[0] == 'BBX': bbx = list(map(int, t[1:5]))
        elif t[0] == 'BITMAP': rows = []
        elif t[0] == 'ENDCHAR':
            w, h, ox, oy = bbx
            top = asc - (oy + h)
            fr = [0] * 8
            for i, r in enumerate(rows):
                y = top + i
                if 0 <= y < 8: fr[y] = (int(r[:2], 16) >> ox) & 0xff
            if cur is not None and cur >= 0: g[chr(cur)] = bytes(fr)
            rows = None
        elif rows is not None:
            rows.append(t[0])
    return g


def bdf_jis16(path):
    """東雲 16（JIS X 0208）: {文字: 16 行（16 ビット）}"""
    f, cur, rows = {}, None, None
    for line in open(path, encoding='latin1'):
        if line.startswith('ENCODING'): cur = int(line.split()[1])
        elif line.startswith('BITMAP'): rows = []
        elif line.startswith('ENDCHAR'):
            try: f[bytes([(cur >> 8) | 0x80, (cur & 0xff) | 0x80]).decode('euc_jp')] = (rows + [0] * 16)[:16]
            except Exception: pass
            rows = None
        elif rows is not None: rows.append(int(line.strip()[:4].ljust(4, '0'), 16))
    return f


def bdf_half16(path):
    """東雲 8x16（ASCII）: {符号: 16 行（上位 8 ビットに左詰め）}"""
    f, cur, rows = {}, None, None
    for line in open(path, encoding='latin1'):
        if line.startswith('ENCODING'): cur = int(line.split()[1])
        elif line.startswith('BITMAP'): rows = []
        elif line.startswith('ENDCHAR'):
            f[cur] = (rows + [0] * 16)[:16]
            rows = None
        elif rows is not None: rows.append(int(line.strip()[:2], 16) << 8)
    return f


def norm(s):
    """訳文を整える: 全角英数は半角へ"""
    out = []
    for ch in s:
        o = ord(ch)
        if 0xff01 <= o <= 0xff5e and (ch.isalnum() or ch in '％＄＃＆＋＝'):
            ch = chr(o - 0xfee0)
        out.append(ch)
    return ''.join(out)


class Codec:
    def __init__(self):
        self.map = {'□': (0x80, 0xc0)}
        self.order = ['□']

    def code(self, ch):
        if ch not in self.map:
            i = len(self.order)
            if i >= len(LEADS) * len(TRAILS): raise SystemExit('too many glyphs')
            self.map[ch] = (LEADS[i // len(TRAILS)], TRAILS[i % len(TRAILS)])
            self.order.append(ch)
        return self.map[ch]

    def enc(self, s):
        out = bytearray()
        for ch in norm(s):
            o = ord(ch)
            if o < 0x80:
                out.append(o)
            else:
                out += bytes(self.code(ch))
        return bytes(out)

    def dec(self, b):
        inv = {v: k for k, v in self.map.items()}
        out = []
        i = 0
        while i < len(b):
            c = b[i]
            if 0x80 <= c < 0xc0 and i + 1 < len(b):
                out.append(inv.get((c, b[i + 1]), '?')); i += 2
            else:
                out.append(chr(c)); i += 1
        return ''.join(out)

    def glyph_section(self):
        """'G' 節: u32 件数, {u16 符号, u8 禁則, u8 0, u8 美咲[8], u16 東雲16[16]}"""
        m8 = bdf_unicode8(T('font', 'misaki_gothic_2nd.bdf'))
        s16 = bdf_jis16(T('font', 'shnmk16.bdf'))
        recs, missing = [], []
        for ch in self.order:
            a, b = self.map[ch]
            m = m8.get(ch) or m8.get(ALIAS.get(ch, ''), None)
            s = s16.get(ch) or s16.get(ALIAS.get(ch, ''), None)
            if m is None or s is None: missing.append(ch)
            m = m or bytes([0x7e, 0x42, 0x42, 0x42, 0x42, 0x42, 0x7e, 0])
            s = s or [0] * 16
            kin = (1 if ch in KIN_HEAD else 0) | (2 if ch in KIN_TAIL else 0)
            recs.append(struct.pack('<HBB', (a << 8) | b, kin, 0) + m + struct.pack('<16H', *s))
        h16 = bdf_half16(T('font', 'shnm8x16a.bdf'))
        for c in range(0x20, 0x7f):
            m = m8.get(chr(c), bytes(8))
            s = h16.get(c, [0] * 16)
            recs.append(struct.pack('<HBB', c, HALF_KIN, 0) + m + struct.pack('<16H', *s))
        return struct.pack('<I', len(recs)) + b''.join(recs), missing


def text_width(b):
    """符号にした文字列の幅（低解像度のドット）"""
    w = 0
    for c in b:
        if c >= 0xc0: w += JPW
        elif c >= 0x80: pass
        elif c >= 0x20: w += ASCW
    return w
