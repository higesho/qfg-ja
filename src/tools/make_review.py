# 対訳チェックのジョブを作る: python -I tools/make_review.py QG1 [単位数=380]
#   text/rv/<作品>/rNN.txt（会話の順。@id 〔部屋/talker〕 EN / JA。機械的な疑いは 注意: 行）
#   担当の出力は text/rv_out/<作品>/rNN.json（[{"key","type","why","ja"}]）。取り込みは apply_review.py
import os, sys, json, glob, re
sys.stdout.reconfigure(encoding='utf-8', errors='replace')
sys.path.insert(0, os.path.dirname(__file__))
from qfmt import T

game = sys.argv[1]
per = int(sys.argv[2]) if len(sys.argv) > 2 else 380
units = json.load(open(T('text', 'src', game + '_msg.json'), encoding='utf-8'))
chunks = {}
for f in sorted(glob.glob(T('text', 'chunks', game, 'c*.json'))):
    for u in json.load(open(f, encoding='utf-8')): chunks[u['id']] = u
tr = {}
for f in sorted(glob.glob(T('text', 'out', game, '*.json'))): tr.update(json.load(open(f, encoding='utf-8')))
gl = []
for l in open(T('text', 'glossary.tsv'), encoding='utf-8'):
    a = l.rstrip('\n').split('\t')
    if len(a) < 2 or a[0] == 'English': continue
    en, ja = a[0], a[1]
    # 対訳表から拾うのは、カタカナを含む訳か、2 語以上がすべて大文字始まりの語だけ
    if re.search('[ァ-ヶ]', ja) or (len(en.split()) >= 2 and all(w[:1].isupper() for w in en.split())):
        gl.append((en, ja))
gl.sort(key=lambda x: -len(x[0]))

out = T('text', 'rv', game)
os.makedirs(out, exist_ok=True)
for f in glob.glob(os.path.join(out, '*.txt')): os.remove(f)
jobs, cur = [], []
for u in units:
    if u['id'] not in tr: continue
    cur.append(u)
    if len(cur) >= per:
        jobs.append(cur); cur = []
if cur: jobs.append(cur)
for i, job in enumerate(jobs):
    L = ['# %s 対訳チェック r%02d（%d 単位）' % (game, i, len(job)), '']
    for u in job:
        g, room, noun, verb, cond, seq = u['id'].split(':')
        c = chunks.get(u['id'], {})
        hint = ''
        if 'label_max' in c: hint = ' [ラベル: 目安 %d 字]' % c['label_max']
        L.append('@%s 〔部屋%s/talker%s〕%s' % (u['id'], room, u['talker'], hint))
        L.append('EN: ' + u['en'].replace('\n', '\\n'))
        ja = tr[u['id']]
        L.append('JA: ' + ja.replace('\n', '\\n'))
        notes = []
        for en, j in gl:
            if re.search(r'\b' + re.escape(en) + r'\b', u['en']) and j not in ja:
                notes.append('用語「%s」→「%s」が訳に無い' % (en, j))
        if re.search('[A-Za-z]{3,}', ja) and not re.search('%[a-z]', ja):
            notes.append('訳に英字がある')
        if notes: L.append('注意: ' + ' / '.join(notes[:3]))
        L.append('')
    open(os.path.join(out, 'r%02d.txt' % i), 'w', encoding='utf-8').write('\n'.join(L))
    print('r%02d' % i, len(job), 'units', len(L), 'lines')
