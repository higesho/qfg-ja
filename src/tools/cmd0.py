"""QG2（SCI0）の命令の選択式の表の元を作る（kq-ja の tools/sci_cmd.py を写して QG2 用に直したもの）
  python -I tools/cmd0.py   … text/cmd/QG2_cmd_en.tsv（訳す元）

said の型（tools/said0.py）を、打てる英文に開く。
  - '>' で終わる型は、同じスクリプトの中でその後に確かめる型（子）とつなぐ
  - ',' と '(…)' は別々の命令に、'|' の語の組は一番ふつうの語に、'[…]' は省く
  - '*'（どの語でも）が要る型は出さない
QG2_cmd_en.tsv: 番号<TAB>スクリプト<TAB>打つ英語<TAB>（空）<TAB>元の型（語の組はすべての語）"""
import os
import sys
HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import cmdres as sr
import said0 as ss

GDIR = {'qg2': os.path.abspath(os.path.join(WORK, '..', 'QG2'))}

PREFER = ['look', 'get', 'take', 'open', 'close', 'talk', 'give', 'show', 'eat', 'drink', 'climb', 'read', 'push',
          'pull', 'kill', 'use', 'put', 'wear', 'throw', 'swim', 'jump', 'enter', 'leave', 'go', 'play', 'say',
          'pick', 'catch', 'cut', 'fill', 'drop', 'dig', 'knock', 'unlock', 'kiss', 'feed', 'search', 'move',
          'listen', 'ride', 'sit', 'stand', 'sleep', 'smell', 'wake', 'help', 'light', 'blow', 'rub', 'wish',
          'in', 'on', 'under', 'off', 'up', 'down', 'around', 'out', 'behind', 'through', 'over']
# 子のない「X>」のうち、持ち物とつなぐ動詞
ITEMVERBS = {'give', 'show', 'use', 'throw', 'put', 'drop', 'return', 'offer'}
GLOBAL_STOP = {'in', 'on', 'off', 'up', 'down', 'me', 'through', 'to', 'at', 'with', 'around', 'out', 'into', 'over', 'under'}
# 間接目的語の前に置く語（型に前置詞がないとき）
PREP2 = {'ask': 'about', 'tell': 'about', 'wish': 'for', 'inquire': 'about', 'give': 'to', 'show': 'to', 'throw': 'at', 'put': 'on', 'feed': 'to', 'tie': 'to', 'play': 'for'}


def vocab_full(g):
    """組番号 → [語]、組番号 → 品詞の旗"""
    d = g.read(6, 900)
    groups, cls = {}, {}
    p = 510
    word = b''
    while p < len(d):
        keep = d[p]; p += 1
        w = bytearray(word[:keep])
        while d[p]:
            w.append(d[p]); p += 1
        p += 1
        word = bytes(w)
        info = (d[p] << 16) | (d[p + 1] << 8) | d[p + 2]; p += 3
        grp = info & 0xFFF
        groups.setdefault(grp, []).append(word.decode('latin-1'))
        cls[grp] = cls.get(grp, 0) | (info >> 12)
    return groups, cls


CLS = {}
ANY, NONE = 4095, 4094     # "*"（どの語でも）と "!*"（語なし）


def split_top(toks, sep):
    """深さ 0 の sep で切る（括弧の中は切らない）"""
    out, cur, dep = [], [], 0
    for t in toks:
        if t in ('(', '['):
            dep += 1
        elif t in (')', ']'):
            dep -= 1
        if t == sep and dep == 0:
            out.append(cur); cur = []
        else:
            cur.append(t)
    out.append(cur)
    return out


def alt_list(toks):
    """',' で分けた候補を開く。'examine<in,on' の 'on' のように前置詞・副詞だけの候補は、前の語の修飾語の候補にする"""
    alts, prev = [], None
    for a in split_top(toks, ','):
        if prev and a and isinstance(a[0], int) and CLS.get(a[0], 0) & 0x50 and not CLS.get(a[0], 0) & 0x900                 and '<' in prev:
            a = prev[:prev.index('<')] + ['<'] + a
        else:
            prev = a
        alts += expand_alt(a)
    return alts


def expand_alt(toks):
    """'/' を含まない並びを、括弧を開いた語と '<' の並びの候補に"""
    res = [[]]
    i = 0
    while i < len(toks):
        t = toks[i]
        if t == '[':
            dep = 1; i += 1
            while dep:
                if toks[i] == '[': dep += 1
                elif toks[i] == ']': dep -= 1
                i += 1
            continue
        if t == '(':
            dep = 1; j = i + 1
            while dep:
                if toks[j] == '(': dep += 1
                elif toks[j] == ')': dep -= 1
                j += 1
            inner = alt_list(toks[i + 1:j - 1])
            res = [r + x for r in res for x in inner]
            i = j
            continue
        res = [r + [t] for r in res]
        i += 1
    return res


def expand(toks):
    """型 → [部分0, 部分1, 部分2] の候補（各部分は語と '<' の並び）"""
    if any(t in ('&', '#') for t in toks):
        return []
    if toks and toks[-1] == '>':
        toks = toks[:-1]
    parts = split_top(toks, '/')
    choices = []
    for p in parts:
        choices.append(alt_list(p))
    res = [[]]
    for alts in choices:
        res = [r + [a] for r in res for a in alts]
    return res


def merge(a, b):
    n = max(len(a), len(b))
    a = a + [[]] * (n - len(a)); b = b + [[]] * (n - len(b))
    return [x + y for x, y in zip(a, b)]


class Eng:
    def __init__(self, groups, cls):
        self.g, self.c = groups, cls

    def word(self, grp):
        ws = self.g.get(grp, [])
        for p in PREFER:
            if p in ws:
                return p
        ws = [w for w in ws if ' ' not in w] or ws
        return min(ws, key=lambda w: (len(w), w)) if ws else None

    def sentence(self, parts):
        """英文と、使った名詞の組番号。出せないときは None"""
        words, nouns = [], []
        if not parts or not parts[0]:
            return None
        for k, part in enumerate(parts[:3]):
            heads, mods, mod = [], [], False
            for t in part:
                if t == '<':
                    mod = True; continue
                if t in (ANY,):
                    return None
                if t == NONE:
                    mod = False; continue
                w = self.word(t)
                if w is None:
                    return None
                (mods if mod else heads).append((t, w))
                mod = False
            if k == 0:
                if not heads:
                    return None
                words += [w for _, w in heads] + [w for _, w in mods]
            else:
                if not heads and not mods:
                    continue
                if k == 2:
                    preps = [w for t, w in mods if self.c.get(t, 0) & 0x10 and not self.c.get(t, 0) & 0x100]
                    if not preps:
                        words.append(PREP2.get(words[0], 'with'))
                adj = [w for t, w in mods]
                words += adj + [w for _, w in heads]
                nouns += [t for t, _ in heads]
        return ' '.join(words), nouns


def tokens(spec):
    return ['<' if t == '<' else t for t in ss.tokens(spec)]


def gen_en(game):
    g = sr.Game(GDIR[game])
    groups, cls = vocab_full(g)
    CLS.update(cls)
    E = Eng(groups, cls)
    # 持ち物の型（スクリプト 0 で直接は呼ばれない型）
    d0 = g.read(2, 0)
    used0 = {c[1] for c in ss.said_calls(d0)}
    items = [s for o, s in ss.said_specs(d0) if o not in used0 and s and s[0] == 0xF2]
    item_groups = set()
    for s in items:
        for t in ss.tokens(s):
            if isinstance(t, int):
                item_groups.add(t)
    rows, seen = [], set()

    def emit(n, chain, from_items):
        alts = [[]]
        for sp in chain:
            alts = [merge(a, b) for a in alts for b in expand(tokens(sp))]
        for parts in alts:
            r = E.sentence(parts)
            if not r:
                continue
            eng, nouns = r
            key = (n, eng)
            if key in seen:
                continue
            seen.add(key)
            need = ''
            hit = [t for t in nouns if t in item_groups]
            if hit and (n == 0 or n >= 500 or from_items):
                need = E.word(hit[0])
            ref = ' + '.join(ss.text(sp, groups) for sp in chain)
            rows.append((n, eng, need, ref))

    for n in g.numbers(2):
        d = g.read(2, n)
        if not ss.said_specs(d):
            continue
        top, kids = ss.tree(d)

        def walk(o, chain):
            sp = ss.spec_at(d, o)
            chain = chain + [sp]
            if sp and sp[-1] == 0xF9:
                ks = kids.get(o, [])
                if ks:
                    for k in ks:
                        walk(k, chain)
                elif any(w in ITEMVERBS for t in ss.tokens(sp) if isinstance(t, int) for w in groups.get(t, [])):
                    for it in items:
                        emit(n, chain + [it], True)
                else:
                    emit(n, chain, False)
            else:
                emit(n, chain, False)
        for t in top:
            walk(t, [])
    out = os.path.join(WORK, 'text', 'cmd')
    os.makedirs(out, exist_ok=True)
    p = os.path.join(out, 'QG2_cmd_en.tsv')
    with open(p, 'w', encoding='utf-8', newline='\n') as f:
        f.write('# 番号\tスクリプト\t打つ英語\t\t元の型\n')
        for i, (n, eng, need, ref) in enumerate(rows):
            f.write('%d\t%d\t%s\t\t%s\n' % (i + 1, n, eng, ref))
    print(p, len(rows), 'rows,', len({r[1] for r in rows}), 'distinct')


if __name__ == '__main__':
    gen_en('qg2')
