# QG5 の訳を QG5_JP\text.tsv（英文 \t 訳、UTF-8）にまとめる
#   python -I qg5/tools/make_tsv.py [出力先フォルダ]   （作業フォルダ _jp で実行）
#   訳の優先順位は QG1〜4 と同じ: text/out < text/review < text/fixes.json、表記の統一は text/postfix.tsv
#   英文は QGM の生の形（改行は \r\n のことがある）をキーにする。\n \r \t \\ は書き方を変えて 1 行にする
import os, sys, json
sys.stdout.reconfigure(encoding='utf-8', errors='replace')
sys.path.insert(0, 'tools')
from make_patch import load_tr

OUT = sys.argv[1] if len(sys.argv) > 1 else 'qg5/build/QG5_JP'
os.makedirs(OUT, exist_ok=True)
tr = load_tr('QG5')
units = json.load(open('text/src/QG5_msg.json', encoding='utf-8'))
raw = {}
for r in json.load(open('qg5/work/qgm_all.json', encoding='utf-8')):
    raw.setdefault(r['text'].replace('\r\n', '\n'), set()).add(r['text'])


def esc(s):
    return s.replace('\\', '\\\\').replace('\r', '\\r').replace('\n', '\\n').replace('\t', '\\t')


lines, miss, n = [], 0, 0
for u in units:
    ja = tr.get(u['id'])
    if not ja or not ja.strip():
        miss += 1; continue
    ja = ja.replace('\r\n', '\n')
    for en in sorted(raw.get(u['en'], {u['en']})):
        j = ja.replace('\n', '\r\n') if '\r\n' in en else ja
        lines.append(esc(en) + '\t' + esc(j))
        n += 1
open(os.path.join(OUT, 'text.tsv'), 'w', encoding='utf-8', newline='\r\n').write(
    '# Quest for Glory V 日本語化の訳文（英文 TAB 訳）。訳を直すときは 2 列目だけを書き換える。\n' + '\n'.join(lines) + '\n')
print('text.tsv', n, 'lines, untranslated', miss)
