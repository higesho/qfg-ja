# SCI0（QG2）の文を抜き出す: python -I tools/extract0.py QG2  -> text/src/QG2_msg.json
# id: "QG2:T:番号:行"（TEXT リソースの行）/ "QG2:S:番号:位置"（スクリプトの文字列、位置は 16 進）
# オブジェクトの名前（name 属性。ゲームが探すのに使う）と、英字のない文字列は除く
import os, sys, json, re, struct, zlib
sys.path.insert(0, os.path.dirname(__file__))
import sci, sci0
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
COLL = os.path.abspath(os.path.join(ROOT, '..'))


def name_offsets(d):
    """オブジェクトとクラスの name 属性（4 番目の変数）が指す文字列の位置"""
    out = set()
    for t, p, sz in sci0.blocks(d):
        if t in (1, 6) and sz >= 4 + 16:
            if struct.unpack_from('<H', d, p + 4)[0] != 0x1234: continue
            out.add(struct.unpack_from('<H', d, p + 4 + 14)[0])
    return out


# 名前でも、画面にそのまま出るので訳すもの（990 ロード画面のクラス Restore はボタンの文字になる）
NAME_TR = {(990, 0xa3e)}


def script_units(d, num=None):
    names = name_offsets(d) - {o for n, o in NAME_TR if n == num}
    rs, _ = sci0.refs(d)
    for o, s in sci0.strings(d):
        if o in names: continue
        if not re.search(rb'[A-Za-z]{2}', s): continue
        yield o, s, rs.get(o, [])


def main(game):
    g = sci.Game0(os.path.join(COLL, game))
    units = []
    first = {}
    crcs = {}
    nums = sorted(set(g.list(2)) | set(g.list(3)))
    for num in nums:
        rows = []
        if num in g.list(2):
            for o, s, r in script_units(g.get(2, num), num):
                rows.append(('%s:S:%d:%x' % (game, num, o), s))
        if num in g.list(3):
            for i, s in enumerate(g.get(3, num).split(b'\0')):
                if s and re.search(rb'[A-Za-z]{2}', s):
                    rows.append(('%s:T:%d:%d' % (game, num, i), s))
        for uid, s in rows:
            crcs[uid] = [zlib.crc32(s), int(b'\r\n' in s)]
            en = s.decode('latin1').replace('\r\n', '\n')
            if not en.strip(): continue
            if en in first:
                first[en]['dup'].append(uid); continue
            u = {'id': uid, 'en': en, 'talker': 0, 'dup': []}
            first[en] = u
            units.append(u)
    os.makedirs(os.path.join(ROOT, 'text', 'src'), exist_ok=True)
    out = os.path.join(ROOT, 'text', 'src', game + '_msg.json')
    json.dump(units, open(out, 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
    json.dump(crcs, open(os.path.join(ROOT, 'text', 'src', game + '_crc.json'), 'w'), indent=0)
    print(out, len(units), 'units', sum(len(u['en']) for u in units), 'chars',
          sum(len(u['dup']) for u in units), 'dups')


if __name__ == '__main__':
    main(sys.argv[1])
