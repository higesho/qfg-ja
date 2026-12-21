# QG2（SCI0）の対訳チェックのジョブを作る: python -I tools/make_review0.py QG2 [単位数=400]
#   text/rv/<作品>/rNN.txt（スクリプト・TEXT の順。@id 〔種類 番号〕 EN / JA。機械的な疑いは 注意: 行）
#   担当の出力は text/rv_out/<作品>/rNN.json（[{"key","type","why","ja"}]）
import os, sys, json, glob, re
sys.stdout.reconfigure(encoding='utf-8', errors='replace')
sys.path.insert(0, os.path.dirname(__file__))
from qfmt import T
from make_patch import load_tr

game = sys.argv[1]
per = int(sys.argv[2]) if len(sys.argv) > 2 else 400
units = json.load(open(T('text', 'src', game + '_msg.json'), encoding='utf-8'))
chunks = {}
for f in sorted(glob.glob(T('text', 'chunks', game, 'c*.json'))):
    for u in json.load(open(f, encoding='utf-8')): chunks[u['id']] = u
tr = load_tr(game)
gl = []
for l in open(T('text', 'glossary.tsv'), encoding='utf-8'):
    a = l.rstrip('\n').split('\t')
    if len(a) < 2 or a[0] == 'English': continue
    en, ja = a[0], a[1]
    if re.search('[ァ-ヶ]', ja) or (len(en.split()) >= 2 and all(w[:1].isupper() for w in en.split())):
        gl.append((en, ja))
gl.sort(key=lambda x: -len(x[0]))

out = T('text', 'rv', game)
os.makedirs(out, exist_ok=True)
for f in glob.glob(os.path.join(out, '*.txt')): os.remove(f)
jobs, cur = [], []
for u in units:
    if u['id'] not in tr or u['id'] not in chunks: continue
    cur.append(u)
    if len(cur) >= per:
        jobs.append(cur); cur = []
if cur: jobs.append(cur)
for i, job in enumerate(jobs):
    L = ['# %s 対訳チェック r%02d（%d 単位）' % (game, i, len(job)), '']
    for u in job:
        p = u['id'].split(':')
        kind = 'スクリプト' if p[1] == 'S' else 'TEXT'
        c = chunks.get(u['id'], {})
        hint = ' [ラベル: 目安 %d 字]' % c['label_max'] if 'label_max' in c else ''
        if u.get('dup'): hint += ' [同じ原文 %d か所]' % (len(u['dup']) + 1)
        L.append('@%s 〔%s %s〕%s' % (u['id'], kind, p[2], hint))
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
