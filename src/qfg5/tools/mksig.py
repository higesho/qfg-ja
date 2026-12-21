# 検索式フックのパターンを Steam 版 QfG5.exe の .text から作り、src/sigs.h に書く
#   python -I tools/mksig.py [QfG5.exe のパス]
# QfG5.exe には再配置表がないので、イメージの範囲に入る 4 バイト値（絶対アドレス）を伏せる。
# 種類 0: 一致位置+距離がその関数、1: その位置の 4 バイト値、2: その位置の call の行き先
import os, struct, sys
import pefile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
EXE = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, '..', '..', 'QG5-', 'QfG5.exe')

pe = pefile.PE(EXE)
BASE = pe.OPTIONAL_HEADER.ImageBase
LO, HI = BASE, BASE + pe.OPTIONAL_HEADER.SizeOfImage
for s in pe.sections:
    if s.Name.rstrip(b'\0') == b'.text':
        CVA = BASE + s.VirtualAddress
        CODE = s.get_data()[:s.Misc_VirtualSize]

MASKED = bytearray(len(CODE))
for i in range(len(CODE) - 3):
    v = struct.unpack_from('<I', CODE, i)[0]
    if LO <= v < HI:
        for k in range(4): MASKED[i + k] = 1
for i in range(len(CODE) - 5):
    b = CODE[i]
    if b in (0xe8, 0xe9):
        t = CVA + i + 5 + struct.unpack_from('<i', CODE, i + 1)[0]
        if CVA <= t < CVA + len(CODE):
            for k in range(1, 5): MASKED[i + k] = 1
    if b == 0x0f and 0x80 <= CODE[i + 1] <= 0x8f and i + 6 <= len(CODE):
        t = CVA + i + 6 + struct.unpack_from('<i', CODE, i + 2)[0]
        if CVA <= t < CVA + len(CODE):
            for k in range(2, 6): MASKED[i + k] = 1

def hits(lo, hi, limit=2):
    pat = CODE[lo:hi]; m = [not MASKED[j] for j in range(lo, hi)]
    k = next((j for j in range(len(m) - 3) if all(m[j:j + 4])), None)
    if k is None: return None
    key = pat[k:k + 4]; out = []; i = CODE.find(key)
    while i >= 0:
        s = i - k
        if s >= 0 and s + len(pat) <= len(CODE) and all(not mm or CODE[s + j] == pat[j] for j, mm in enumerate(m)):
            out.append(s)
            if len(out) >= limit: break
        i = CODE.find(key, i + 1)
    return out

def make(va, pres=(0, 8, 16, 24, 32), minpost=16):
    t = va - CVA
    for post in range(minpost, 129, 4):
        for pre in pres:
            lo, hi = t - pre, t + post
            if lo < 0: continue
            if sum(1 for j in range(lo, hi) if not MASKED[j]) < 10: continue
            if hits(lo, hi) == [lo]:
                s = ' '.join('??' if MASKED[j] else '%02x' % CODE[j] for j in range(lo, hi))
                return s, pre
    return None

def calls_to(target):
    out = []
    for i in range(len(CODE) - 5):
        if CODE[i] == 0xe8 and CVA + i + 5 + struct.unpack_from('<i', CODE, i + 1)[0] == target: out.append(CVA + i)
    return out

SIGS = [
    ('QGM_PARSE', 0x4d5ad0, 0),   # 文の表（QGM）を読む: thiscall (buf, size)、this+4 = 部屋番号
    ('F_WIDTH',   0x4cbac0, 0),   # Font::Width(str)
    ('F_WIDTHN',  0x4cbb00, 0),   # Font::Width(str, n)
    ('F_FIT',     0x4cbb40, 0),   # Font::Fit(str, maxw) 何バイト入るか
    ('F_DRAW',    0x4cbb80, 0),   # Font::Draw(str, surf, pos, color, flag)
    ('F_DRAWN',   0x4cc3d0, 0),   # Font::Draw(str, n, surf, pos, color, flag)
    ('TM_WRAP',   0x4cce00, 0),   # TextMan::LineLen(str, maxw, style) 1 行の長さ（語の切れ目）
    ('TM_HEIGHT', 0x4ccee0, 0),   # TextMan::LineHeight(style) 行の高さ
    ('MV_PLAY',   0x493830, 0),   # Movie::Play(num, callback, flag)  num<=1 が 01.MOV（オープニング）
    ('MV_UPDATE', 0x493c40, 0),   # Movie::Update()  再生中は毎フレーム。this+0 が再生中、+0xc が QuickTime の Movie
]

if __name__ == '__main__':
    out = []
    for name, va, kind in SIGS:
        r = make(va, (0,))
        if r: s, pre = r; out.append((name, s, pre, 0, va))
        else:
            for site in calls_to(va):
                r = make(site)
                if r: s, pre = r; out.append((name, s, pre, 2, site)); break
        if not r: raise SystemExit('not unique: %s %08x' % (name, va))
        print('%-10s kind=%d site=%08x pre=%2d len=%d' % (name, out[-1][3], out[-1][4], out[-1][2], len(out[-1][1].split())))
    lines = ['    { "%s", "%s", %d, %d },   /* Steam %08x */' % (n, s, pre, k, site) for n, s, pre, k, site in out]
    hdr = ('/* 検索式フックのパターン（tools/mksig.py が Steam 版 QfG5.exe の .text から作る。手で直さない）\n'
           '   pat: 伏せ字付きバイト列、off: 一致位置から目的の位置までの距離\n'
           '   kind 0: その位置、1: その位置の 4 バイト値、2: その位置の call の行き先 */\n'
           '#pragma once\n'
           'typedef struct { const char *name, *pat; int off, kind; } Sig;\n'
           'enum { ' + ', '.join('S_' + e[0] for e in SIGS) + ', S_COUNT };\n'
           '#ifdef QJP_SIGS_TABLE\n'
           'static const Sig g_sigs[S_COUNT] = {\n' + '\n'.join(lines) + '\n};\n'
           '#endif\n')
    p = os.path.join(ROOT, 'src', 'sigs.h')
    open(p, 'w', encoding='utf-8', newline='\r\n').write(hdr)
    print(p)
