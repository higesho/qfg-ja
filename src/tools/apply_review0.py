# QG2 の対訳チェックの直しを取り込む: python -I tools/apply_review0.py QG2 [却下の鍵 ...]
#   text/rv_out/<作品>/r*.json → 形を調べて text/review/<作品>/rv1.json（{id: 訳}）
#   読む用の一覧: work/qg2/rv_report.txt（原文・旧訳・新訳・理由）
import os, sys, json, glob, re
sys.stdout.reconfigure(encoding='utf-8', errors='replace')
sys.path.insert(0, os.path.dirname(__file__))
from qfmt import T
from check_chunk import problems, zw
from make_patch import load_tr

game = sys.argv[1]
reject = set(sys.argv[2:])
chunks = {}
for f in sorted(glob.glob(T('text', 'chunks', game, 'c*.json'))):
    for u in json.load(open(f, encoding='utf-8')): chunks[u['id']] = u
old = load_tr(game)
rej_f = T('text', 'review', game + '_reject.json')
if os.path.exists(rej_f): reject |= set(json.load(open(rej_f, encoding='utf-8')))
res, rep, bad, types = {}, [], 0, {}
for f in sorted(glob.glob(T('text', 'rv_out', game, 'r*.json'))):
    try: rv = json.load(open(f, encoding='utf-8'))
    except Exception as e: print('bad json', f, e); bad += 1; continue
    for r in rv:
        k, ja = r.get('key'), r.get('ja')
        if k not in chunks or not isinstance(ja, str): print(os.path.basename(f), k, 'unknown key'); bad += 1; continue
        if k in reject: continue
        u = dict(chunks[k])
        if 'label_max' in u: u['label_max'] *= 2          # 見出し・選択肢は目安の 2 倍まで
        pr = problems(u, ja)
        if ja != ja.strip() and ja.strip() == old.get(k, '').strip(): pr.append('only spaces')
        en = u['en']
        # SCI0 は文字列の前後の空白をそのまま書く。SCI1.1（make_patch が英文の空白を付け直す）では見ない
        if game == 'QG2' and ((en[:1] == ' ') != (ja[:1] == ' ') or (en[-1:] == ' ') != (ja[-1:] == ' ')): pr.append('edge spaces differ')
        if pr: print(os.path.basename(f), k, pr); bad += 1; continue
        res[k] = ja
        t = r.get('type', '?'); types[t] = types.get(t, 0) + 1
        rep.append('@%s [%s] %s\nEN: %s\n旧: %s\n新: %s\n' % (k, t, r.get('why', ''), en.replace('\n', '\\n'),
                                                         old.get(k, '').replace('\n', '\\n'), ja.replace('\n', '\\n')))
os.makedirs(T('text', 'review', game), exist_ok=True)
json.dump(res, open(T('text', 'review', game, 'rv1.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
open(T('work', game.lower(), 'rv_report.txt'), 'w', encoding='utf-8').write('\n'.join(rep))
print('applied', len(res), 'problems', bad, types)
