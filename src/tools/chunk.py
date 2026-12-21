# 翻訳用のチャンクを作る: python -I tools/chunk.py QG1  -> text/chunks/QG1/c###.json
#  部屋（メッセージの番号）の順に約 LIMIT 字ずつ。1 件 = {id, en, talker, [label_max]}
#  label_max: 句読点のない短い語（メニュー・話題・能力値の名前など）は、全角でこの字数以内に
import os, sys, json, re, math
sys.path.insert(0, os.path.dirname(__file__))
from qfmt import T

LIMIT = int(os.environ.get('CHUNK', '13000'))


def is_label(en):
    s = en.strip()
    return len(s) <= 24 and not re.search(r'[.!?"]', s) and len(s.split()) <= 3


def main(game):
    out = T('text', 'chunks', game)
    os.makedirs(out, exist_ok=True)
    for f in os.listdir(out): os.remove(os.path.join(out, f))
    units = json.load(open(T('text', 'src', game + '_msg.json'), encoding='utf-8'))
    cur, n, k = [], 0, 0
    def flush():
        nonlocal cur, n, k
        json.dump(cur, open(os.path.join(out, 'c%03d.json' % k), 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
        k += 1; cur, n = [], 0
    prev_room = None
    sci0 = game == 'QG2'
    if sci0:
        from keep0 import keep
    for u in units:
        if sci0 and keep(u['id'], u['en']): continue
        room = u['id'].split(':')[2 if sci0 else 1]
        if cur and ((n + len(u['en']) > LIMIT and room != prev_room) or n > LIMIT * 1.5):
            flush()
        x = {'id': u['id'], 'en': u['en']} if sci0 else {'id': u['id'], 'en': u['en'], 'talker': u['talker']}
        if is_label(u['en']):
            x['label_max'] = max(2, math.ceil(len(u['en'].strip()) * 5 / 8))
        cur.append(x)
        n += len(u['en'])
        prev_room = room
    if cur: flush()
    print(game, 'chunks', k)


if __name__ == '__main__':
    main(sys.argv[1])
