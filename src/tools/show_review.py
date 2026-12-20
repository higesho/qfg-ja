# 対訳チェックの直しを並べて見る・検査する: python -I tools/show_review.py QG1 [type...]
import os, sys, json, glob, re
sys.stdout.reconfigure(encoding='utf-8', errors='replace')
sys.path.insert(0, os.path.dirname(__file__))
from qfmt import T
game = sys.argv[1]; only = sys.argv[2:]
src = {u['id']: u for u in json.load(open(T('text', 'src', game + '_msg.json'), encoding='utf-8'))}
tr = {}
for f in sorted(glob.glob(T('text', 'out', game, '*.json'))): tr.update(json.load(open(f, encoding='utf-8')))
n = bad = 0
for f in sorted(glob.glob(T('text', 'rv_out', game, '*.json'))):
    for r in json.load(open(f, encoding='utf-8')):
        k = r['key']; n += 1
        if k not in src: print('!! unknown key', k); bad += 1; continue
        en, ja = src[k]['en'], r['ja']
        pr = []
        for fm in ('%d', '%s', '%u', '%c', '%x'):
            if en.count(fm) != ja.count(fm): pr.append('format ' + fm)
        if en.count('\n') != ja.count('\n'): pr.append('newline %d/%d' % (en.count('\n'), ja.count('\n')))
        if en.count('|') != ja.count('|'): pr.append('bar')
        if re.search('[\u2018\u2019\u201c\u201d]', ja): pr.append('curly quote')
        if pr: bad += 1
        if only and r['type'] not in only and not pr: continue
        print('== %s [%s] %s %s' % (k, r['type'], r.get('why', ''), ' '.join('!!' + p for p in pr)))
        print('EN:', en.replace('\n', '\\n'))
        print('旧:', tr.get(k, '').replace('\n', '\\n'))
        print('新:', ja.replace('\n', '\\n'))
print(n, 'changes,', bad, 'with problems')
