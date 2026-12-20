# 対訳チェックの直し（text/review/NAME.json）の形を確かめる
import os, sys, json
sys.stdout.reconfigure(encoding='utf-8', errors='replace')
sys.path.insert(0, os.path.dirname(__file__))
from dlfmt import T, Codec
from check_chunk import problems
from make_patch import unesc


def main():
    cd = Codec()
    tot = 0
    for name in sys.argv[1:]:
        src = {u['id']: u for u in json.load(open(T('text', 'chunks', name + '.json'), encoding='utf-8'))}
        p = T('text', 'review', name + '.json')
        if not os.path.exists(p): print(name, 'no review file'); continue
        try:
            rv = json.load(open(p, encoding='utf-8'))
        except Exception as e:
            print(name, 'json error', e); tot += 1; continue
        for k, v in rv.items():
            if k not in src: print('   ', k, 'unknown id'); tot += 1; continue
            pr = problems(src[k], v)
            if 'max_bytes' not in src[k] and len(cd.enc(unesc(v))) > 599: pr.append('card too long %d > 599' % len(cd.enc(unesc(v))))
            for x in pr: print('   ', k, x); tot += 1
        print(name, len(rv), 'changes')
    print('total problems', tot)


if __name__ == '__main__':
    main()
