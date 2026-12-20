# 試験版 DLL が書いた drawn.txt（描いた文字列）から、英語の残りらしい行を出す
# 小文字で始まる英単語（3 字以上）を含む行。固有名詞（大文字始まり）や単位は外す
import os, re, sys
sys.stdout.reconfigure(encoding='utf-8', errors='replace')
p = os.path.join(os.environ['LOCALAPPDATA'], 'QFG_JP', os.environ.get('QF_GAME', 'QG1'), 'drawn.txt')
OK = {'lbs', 'pf', 'gr', 'fl', 'der', 'die', 'das', 'von', 'zu', 'und', 'am', 'im', 'an', 'auf', 'bei', 'al'}
seen = set()
for raw in open(p, 'rb').read().split(b'\n'):
    segs = re.findall(rb'[\x20-\x7e]+', re.sub(rb'[\xb0-\xfe][\x80-\xaf]', b'\x01', raw))
    txt = ' / '.join(s.decode('latin1').strip() for s in segs if s.strip())
    words = [w for w in re.findall(r"[A-Za-z']+", txt) if w[0].islower() and len(w) >= 3 and w not in OK]
    if words and txt not in seen:
        seen.add(txt)
        print(txt)
