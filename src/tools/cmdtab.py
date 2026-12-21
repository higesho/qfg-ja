# 命令の選択窓の表（パッチデータの 'C' 節）を作る。make_patch.py から呼ぶ
#   元: text/cmd/QG2_cmd_en.tsv（tools/cmd0.py）+ text/cmd/out/j*.json（訳）+ text/cmd/fix.json（手直し、最優先）
#   fix.json: {"番号": {"v": 動詞, "o": 物} | {"drop": 理由}}
#   'C' 節: 作品名[4], u32 件数, {u16 スクリプト, u8 鍵の長さ, u8 動詞の長さ, u8 物の長さ, u8 英語の長さ, 動詞, 物, 英語, 鍵}
#   鍵: スクリプト 0（どこでも読み込まれている）の物の命令は、その物の名前を画面で一度見るまで出さない（持ち物を先に見せない）
#   スクリプト 0xffff の行は、物のない命令の名前（「（そのまま）」）
import os, json, glob, struct
from qfmt import T

# 動詞の表記をそろえる
VNORM = {'鍵開けする': '錠を開ける', '解錠する': '錠を開ける', '開錠する': '錠を開ける', '鍵を開ける': '錠を開ける',
         '挨拶する': 'あいさつする', '感謝する': '礼を言う', '油をさす': '油を差す', '忍ぶ': '忍び歩く', '止める': '止まる',
         '調べる': '探す', '斬る': '切る'}
# 動詞の並び（ここにない動詞は、よく出る順に後ろへ）
FIRST = ['見る', '探す', '話す', '尋ねる', '答える', '取る', '使う', '渡す', '見せる', '開ける', '閉める', '買う', '売る',
         '値切る', '払う', '注文する', '食べる', '飲む', '読む', '唱える', '投げる', '戦う', '登る', '座る', '立つ', '休む', '眠る']
ONLY = '（そのまま）'


def load(game):
    rows = [l.rstrip('\n').split('\t') for l in open(T('text', 'cmd', game + '_cmd_en.tsv'), encoding='utf-8') if not l.startswith('#')]
    tr = {}
    for f in sorted(glob.glob(T('text', 'cmd', 'out', 'j*.json'))):
        tr.update(json.load(open(f, encoding='utf-8')))
    fx = T('text', 'cmd', 'fix.json')
    if os.path.exists(fx): tr.update(json.load(open(fx, encoding='utf-8')))
    out = []
    for r in rows:
        x = tr.get(r[0])
        if not x or 'drop' in x or x.get('answer'): continue
        v, o = x['v'].strip(), x.get('o', '').strip()
        if v in ('はい', 'いいえ') and not o: v, o = '答える', v
        v = VNORM.get(v, v)
        out.append((int(r[1]), v, o, r[2]))
    return out


def section(game, cd, errors):
    rows = load(game)
    freq = {}
    for s, v, o, e in rows: freq[v] = freq.get(v, 0) + 1
    rank = {v: (FIRST.index(v) if v in FIRST else 100 - min(freq[v], 99)) for v in freq}
    order = {id(r): i for i, r in enumerate(rows)}
    rows.sort(key=lambda r: (rank[r[1]], r[1], r[2] != '', order[id(r)]))
    body = bytearray()
    n = 0
    for s, v, o, e in [(0xffff, ONLY, '', '')] + rows:
        key = o.split('から')[-1] if s == 0 and o and o not in ('はい', 'いいえ') else ''
        vb, ob, eb, kb = cd.enc(v), cd.enc(o), e.encode('ascii', 'replace'), cd.enc(key)
        if len(vb) > 255 or len(ob) > 255 or len(eb) > 255: errors.append('cmd %s: too long' % e); continue
        if not eb and s != 0xffff: errors.append('cmd %s/%s: no English' % (v, o)); continue
        body += struct.pack('<HBBBB', s, len(kb), len(vb), len(ob), len(eb)) + vb + ob + eb + kb
        n += 1
    print('%s commands: %d rows, %d verbs' % (game, n - 1, len(freq)))
    return game.encode().ljust(4, b'\0') + struct.pack('<I', n) + bytes(body)
