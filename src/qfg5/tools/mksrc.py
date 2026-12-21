# QG5 の訳す文の一覧 text/src/QG5_msg.json を作る（重複は最初の 1 件、開発用の文は除く）
#   id = QG5:部屋:noun:verb:cond:seq（同じ id が重なるときは #2 を付ける）
import json, struct, re, collections, os
rows = json.load(open('qg5/work/qgm_all.json', encoding='utf-8'))
def key(r):
    h = bytes.fromhex(r['hdr']); w = struct.unpack('<8H', h[:16])
    return w
order = {'HDN.SPK': 0, 'loose': 1, 'CDN.SPK': 2}
rows.sort(key=lambda r: (r['room'], order[r['src']], key(r)[0], key(r)[1], key(r)[2], key(r)[3]))
DEV = re.compile(r'^(\*\*\*|Cue \d|Error \d)|Temporary message|^\*?-+o?$|^\*$')
seen = {}; out = []; ids = collections.Counter(); skipped = []
for r in rows:
    t = r['text'].replace('\r\n', '\n')
    if not t.strip() or t in seen: continue
    if DEV.search(t.strip()) or r['room'] in (475,):
        skipped.append(t); seen[t] = 1; continue
    w = key(r)
    i = 'QG5:%d:%d:%d:%d:%d' % (r['room'], w[0], w[1], w[2], w[3])
    ids[i] += 1
    if ids[i] > 1: i += '#%d' % ids[i]
    seen[t] = 1
    out.append({'id': i, 'en': t, 'talker': w[4]})
json.dump(out, open('text/src/QG5_msg.json', 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
print(len(out), 'skipped', len(skipped)); print(skipped[:40])
