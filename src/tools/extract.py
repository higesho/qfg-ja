# メッセージ（SCI1.1 の message リソース）を抜き出す
#   python -I tools/extract.py QG1   -> text/src/QG1_msg.json
# 1 件 = {"id": "QG1:部屋:noun:verb:cond:seq", "en": 英文（\r\n は \n）, "talker": n, "dup": [同じ英文の別 id]}
import os, sys, json, struct
sys.path.insert(0, os.path.dirname(__file__))
import sci
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
COLL = os.path.abspath(os.path.join(ROOT, '..'))


def read_msg(d):
    ver = struct.unpack_from('<I', d, 0)[0]
    if ver >= 4000:
        cnt = struct.unpack_from('<H', d, 8)[0]; rs = 11; hs = 10
    else:
        cnt = struct.unpack_from('<H', d, 6)[0]; rs = 10; hs = 8
    out = []
    for i in range(cnt):
        r = d[hs + i * rs: hs + (i + 1) * rs]
        noun, verb, cond, seq, talker = r[0], r[1], r[2], r[3], r[4]
        off = struct.unpack_from('<H', r, 5)[0]
        e = d.index(b'\0', off)
        out.append((noun, verb, cond, seq, talker, d[off:e]))
    return ver, out


def main(game):
    gd = os.path.join(COLL, game)
    g = sci.Game(gd, 'MESSAGE.MAP') if os.path.exists(os.path.join(gd, 'MESSAGE.MAP')) else sci.Game(gd)
    units = []
    first = {}
    for num in g.list(0x8f):
        d = g.get(0x8f, num)
        ver, recs = read_msg(d)
        for noun, verb, cond, seq, talker, s in recs:
            en = s.decode('latin1').replace('\r\n', '\n')
            uid = '%s:%d:%d:%d:%d:%d' % (game, num, noun, verb, cond, seq)
            if not en.strip():
                continue
            if en in first:
                first[en]['dup'].append(uid)
                continue
            u = {'id': uid, 'en': en, 'talker': talker, 'dup': []}
            first[en] = u
            units.append(u)
    os.makedirs(os.path.join(ROOT, 'text', 'src'), exist_ok=True)
    out = os.path.join(ROOT, 'text', 'src', game + '_msg.json')
    json.dump(units, open(out, 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
    print(out, len(units), 'units', sum(len(u['en'].split()) for u in units), 'words')


if __name__ == '__main__':
    main(sys.argv[1])
