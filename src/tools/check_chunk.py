# 訳文の形を確かめる: python -I tools/check_chunk.py QG1 [c000 ...]
#   未訳・空・改行の数・%d などの書式・|f| などの制御・ラベルの長さ・全角英数・英語の残り
import os, sys, json, re, collections
sys.stdout.reconfigure(encoding='utf-8', errors='replace')
sys.path.insert(0, os.path.dirname(__file__))
from qfmt import T, norm


def zw(s):
    """全角換算の字数（半角は 0.5）"""
    return sum(1 if ord(c) >= 0x80 else 0.5 for c in norm(s))


def problems(u, ja):
    en = u['en']
    p = []
    if not isinstance(ja, str) or not ja.strip():
        return ['empty']
    if en.count('\n') and not ja.count('\n'): p.append('newlines %d -> 0' % en.count('\n'))
    fe, fj = sorted(re.findall(r'%[-+0-9.]*[lF]?[a-zA-Z]', en)), sorted(re.findall(r'%[-+0-9.]*[lF]?[a-zA-Z]', ja))
    if fe != fj: p.append('format %s -> %s' % (fe, fj))
    ce, cj = re.findall(r'\|[^|]*\|', en), re.findall(r'\|[^|]*\|', ja)
    if ce != cj: p.append('codes %s -> %s' % (ce, cj))
    if 'label_max' in u and zw(ja.strip()) > u['label_max']:
        p.append('label too long %.1f > %d' % (zw(ja.strip()), u['label_max']))
    plain = re.sub(r'%[-+0-9.]*[lF]?[a-zA-Z]', ' ', ja)
    jpn = sum(1 for c in plain if ord(c) >= 0x3000)
    words = re.findall(r'[A-Za-z]{3,}', plain)
    if len(en) > 30 and jpn < len(plain) * 0.25: p.append('untranslated?')
    if len(words) > 4: p.append('english left? %s' % ' '.join(words[:6]))
    if re.search(r'[ａ-ｚＡ-Ｚ０-９]', ja): p.append('fullwidth ascii')
    if re.search(r'[\u00a0-\u00ff\u2018\u2019\u201c\u201d]', ja): p.append('latin1/curly quote')
    return p


def check(game, name):
    src = json.load(open(T('text', 'chunks', game, name + '.json'), encoding='utf-8'))
    op = T('text', 'out', game, name + '.json')
    if not os.path.exists(op): return None
    try:
        out = json.load(open(op, encoding='utf-8'))
    except Exception as e:
        return [('*', 'json %s' % e)]
    bad = []
    for u in src:
        if u['id'] not in out: bad.append((u['id'], 'missing')); continue
        for p in problems(u, out[u['id']]): bad.append((u['id'], p))
    return bad


def main():
    game = sys.argv[1]
    names = sys.argv[2:] or sorted(f[:-5] for f in os.listdir(T('text', 'chunks', game)) if f.endswith('.json'))
    tot = 0
    for n in names:
        b = check(game, n)
        if b is None: print(n, 'no output'); continue
        tot += len(b)
        print(n, 'ok' if not b else '%d problems' % len(b))
        for i, p in b[:30]: print('   ', i, p)
    print('total problems', tot)


if __name__ == '__main__':
    main()
