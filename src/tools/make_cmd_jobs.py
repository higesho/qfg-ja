# 命令の選択式: 訳す依頼の束を作る
#   python -I tools/make_cmd_jobs.py  -> text/cmd/jobs/jNN.txt（スクリプトごとにまとめて約 250 行ずつ）
#   各行: 番号<TAB>打つ英語<TAB>元の型。スクリプトの頭に、そのスクリプトの本編の訳（場面の手がかり）を数行付ける
import os, sys, json, glob, collections
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
T = lambda *a: os.path.join(ROOT, *a)

rows = []
for l in open(T('text', 'cmd', 'QG2_cmd_en.tsv'), encoding='utf-8'):
    if l.startswith('#'): continue
    f = l.rstrip('\n').split('\t')
    rows.append((int(f[0]), int(f[1]), f[2], f[4]))
units = json.load(open(T('text', 'src', 'QG2_msg.json'), encoding='utf-8'))
tr = {}
for f in sorted(glob.glob(T('text', 'out', 'QG2', '*.json'))) + sorted(glob.glob(T('text', 'review', 'QG2', '*.json'))):
    tr.update(json.load(open(f, encoding='utf-8')))
ctx = collections.defaultdict(list)
for u in units:
    p = u['id'].split(':')
    if p[1] != 'S': continue
    ja = tr.get(u['id'])
    if ja and 8 <= len(ja) <= 90: ctx[int(p[2])].append(ja.replace('\n', ' '))
by = collections.OrderedDict()
for r in rows: by.setdefault(r[1], []).append(r)
os.makedirs(T('text', 'cmd', 'jobs'), exist_ok=True)
for f in glob.glob(T('text', 'cmd', 'jobs', 'j*.txt')): os.remove(f)
job, cur, n = 0, [], 0
def flush():
    global job, cur, n
    if not cur: return
    open(T('text', 'cmd', 'jobs', 'j%02d.txt' % job), 'w', encoding='utf-8').write('\n'.join(cur) + '\n')
    job += 1; cur = []; n = 0
for scr, rs in by.items():
    if n and n + len(rs) > 260: flush()
    cur.append('== スクリプト %d（%d 行）' % (scr, len(rs)))
    for c in ctx.get(scr, [])[:10]: cur.append('# 場面: ' + c)
    for r in rs: cur.append('%d\t%s\t%s' % (r[0], r[2], r[3]))
    n += len(rs)
flush()
print(job, 'jobs')
