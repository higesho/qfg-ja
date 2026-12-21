# build/patch.bin（DLL に入れるパッチデータ）を作る
#   python -I tools/make_patch.py [QG1 ...]
#   訳: text/out/<作品>/*.json（翻訳の出力）< text/review/<作品>/*.json（対訳チェック）< text/fixes.json（手直し、最優先）
#   表記の統一: text/postfix.tsv（英語の行頭 # は注記）
import os, sys, json, glob, re, struct, zlib
sys.stdout.reconfigure(encoding='utf-8', errors='replace')
sys.path.insert(0, os.path.dirname(__file__))
import qfmt
from qfmt import T

GAMES = sys.argv[1:] or ['QG1']


def load_tr(game):
    tr = {}
    for d in ('out', 'review'):
        for f in sorted(glob.glob(T('text', d, game, '*.json'))):
            try: tr.update(json.load(open(f, encoding='utf-8')))
            except Exception as e: print('bad json', f, e)
    fx = T('text', 'fixes.json')
    if os.path.exists(fx): tr.update({k: v for k, v in json.load(open(fx, encoding='utf-8')).items() if k.startswith(game + ':')})
    pf = T('text', 'postfix.tsv')
    if os.path.exists(pf):
        rep = [l.rstrip('\r\n').split('\t') for l in open(pf, encoding='utf-8') if l.strip() and not l.startswith('#')]
        for k in tr:
            for a, b in rep: tr[k] = tr[k].replace(a, b)
    return tr


def rep_of():
    pf = T('text', 'postfix.tsv')
    if not os.path.exists(pf): return []
    return [l.rstrip('\r\n').split('\t') for l in open(pf, encoding='utf-8') if l.strip() and not l.startswith('#')]


def sec(t, body):
    return t.encode() + struct.pack('<I', len(body)) + body


SCI0_GAMES = ('QG2',)


def sci0_sections(game, tr, units, cd, secs, errors, stats):
    """SCI0: 'S'（スクリプトの文字列 {u16 番号, u16 位置, u32 crc, u16 長さ, 本文}）と 'X'（TEXT の行、同じ形で位置の代わりに行）"""
    from keep0 import keep
    crcs = json.load(open(T('text', 'src', game + '_crc.json'), encoding='utf-8'))
    ss, xs = [], []
    done = 0
    skip = set(os.environ.get('QG2_SKIP', '').split(','))     # 試験: 飛ばす番号（S810 / T70 / 810）
    for u in units:
        if keep(u['id'], u['en']): continue
        g_, k_, n_, p_ = u['id'].split(':')
        if n_ in skip or k_ + n_ in skip or u['id'] in skip: continue
        if os.environ.get('QG2_ONLY') and u['id'] not in os.environ['QG2_ONLY'].split(','): continue
        ja = tr.get(u['id'])
        if ja is None: continue
        done += 1
        en = u['en']
        j = ja.strip(' ')
        lead = len(en) - len(en.lstrip(' ')); trail = len(en) - len(en.rstrip(' '))
        j = ' ' * lead + j + ' ' * trail
        j = j.replace('\r\n', '\n')
        if re.match(r'^[A-Z][A-Za-z\' -]*:$', en) and not j.endswith((':', '：')): j = j.rstrip() + ':'   # 台詞の窓の見出し
        j = j.replace('：', ':') if re.match(r'^[A-Z][A-Za-z\' -]*:$', en) else j
        fe = re.findall(r'%[-+0-9.]*[a-zA-Z]', en); fj = re.findall(r'%[-+0-9.]*[a-zA-Z]', j)
        if fe[:len(fj)] != fj: errors.append('%s: format %s -> %s' % (u['id'], fe, fj))
        for cid in [u['id']] + u.get('dup', []):
            if keep(cid, en): continue
            crc, crlf = crcs[cid]
            b = cd.enc(j.replace('\n', '\r\n') if crlf else j)
            if 0 in b: errors.append('%s: NUL' % cid); b = b.replace(b'\0', b'')
            g, kind, num, pos = cid.split(':')
            (ss if kind == 'S' else xs).append((int(num), int(pos, 16) if kind == 'S' else int(pos), crc, b))
    for t, ents in (('S', ss), ('X', xs)):
        ents.sort()
        hb = game.encode().ljust(4, b'\0') + struct.pack('<I', len(ents))
        for n, off, crc, b in ents: hb += struct.pack('<HHIH', n, off, crc, len(b)) + b
        secs.append(sec(t, hb))
    stats[game] = (done, len([u for u in units if not keep(u['id'], u['en'])]))
    print('%s: script strings %d, text lines %d' % (game, len(ss), len(xs)))


def main():
    cd = qfmt.Codec()
    secs = []
    errors, stats = [], {}
    for game in GAMES:
        tr = load_tr(game)
        units = json.load(open(T('text', 'src', game + '_msg.json'), encoding='utf-8'))
        if game in SCI0_GAMES:
            sci0_sections(game, tr, units, cd, secs, errors, stats)
            if os.path.exists(T('text', 'cmd', game + '_cmd_en.tsv')):      # 命令の選択窓（tools/cmdtab.py）
                import cmdtab
                secs.append(sec('C', cmdtab.section(game, cd, errors)))
            continue
        bymsg = {}
        done = 0
        for u in units:
            ja = tr.get(u['id'])
            if ja is None: continue
            done += 1
            en = u['en']
            j = ja.strip(' ')
            # 英文の頭と末尾の空白（表の桁合わせ）を残す
            lead = len(en) - len(en.lstrip(' ')); trail = len(en) - len(en.rstrip(' '))
            j = ' ' * lead + j + ' ' * trail
            j = j.replace('\r\n', '\n').replace('\n', '\r\n')
            b = cd.enc(j)
            if 0 in b: errors.append('%s: NUL' % u['id']); b = b.replace(b'\0', b'')
            if any(0x80 <= ord(ch) < 0x100 for ch in qfmt.norm(j)): errors.append('%s: latin-1 char' % u['id'])
            for cid in [u['id']] + u.get('dup', []):
                g, num, noun, verb, cond, seq = cid.split(':')
                bymsg.setdefault(int(num), []).append((int(noun), int(verb), int(cond), int(seq), b))
        mb = bytearray()
        for num in sorted(bymsg):
            recs = bymsg[num]
            mb += struct.pack('<HH', num, len(recs))
            for n, v, c, s, b in recs:
                mb += struct.pack('<BBBBH', n, v, c, s, len(b)) + b
        body = game.encode().ljust(4, b'\0') + struct.pack('<I', len(bymsg)) + bytes(mb)
        secs.append(sec('M', body))
        stats[game] = (done, len(units))
        # ---- heap の文字列（text/heap_<作品>.json {"番号:位置(16進)": 訳}）。元の文字列は crc だけ持つ
        hf = T('text', 'heap_%s.json' % game)
        if os.path.exists(hf):
            import sci
            gm = sci.Game(os.path.join(T('test'), 'game_' + game))
            hj = json.load(open(hf, encoding='utf-8'))
            ents = []
            for k, ja in hj.items():
                n, off = k.split(':'); n = int(n); off = int(off, 16)
                h = gm.get(0x91, n)
                if not h or off >= len(h): errors.append('heap %s: not found' % k); continue
                en = h[off:h.index(b'\0', off)]
                for a, b2 in rep_of():
                    ja = ja.replace(a, b2)
                b = cd.enc(ja.replace('\r\n', '\n').replace('\n', '\r\n')) if ja else b''
                if en.count(b'%') != b.count(b'%'): errors.append('heap %s: format count' % k)
                ents.append((n, off, zlib.crc32(en), b))
            ents.sort()
            hb = game.encode().ljust(4, b'\0') + struct.pack('<I', len(ents))
            for n, off, crc, b in ents: hb += struct.pack('<HHIH', n, off, crc, len(b)) + b
            secs.append(sec('H', hb))
            print('%s heap: %d strings' % (game, len(ents)))
    # ---- 画像の中の文字（拡大前の画面 work/src_*.bin から英字の形を取る）
    imf = T('text', 'imgtext.json')
    imgs = [e for e in (json.load(open(imf, encoding='utf-8')) if os.path.exists(imf) else []) if e['game'] in GAMES]
    ib = struct.pack('<I', len(imgs))
    for e in imgs:
        scr = open(T('work', 'src_%s.bin' % e.get('msrc', e['src'])), 'rb').read()
        # 型は msrc の画面の mc1-3 の色から取ることもできる（同じ字の、色だけ違う形のとき）
        c1 = e.get('mc1', e['c1']); c2 = e.get('mc2', e.get('c2', [255, 0])); c3 = e.get('mc3', e.get('c3', [255, 0]))
        bits = bytearray((e['w'] * e['h'] + 7) // 8)
        for y in range(e['h']):
            for x in range(e['w']):
                c = scr[(e['y'] + y) * 320 + e['x'] + x]
                if c1[0] <= c <= c1[1] or c2[0] <= c <= c2[1] or c3[0] <= c <= c3[1]: k = y * e['w'] + x; bits[k >> 3] |= 1 << (k & 7)
        if not any(bits): errors.append('imgtext %s: no text pixels' % e['ja'])
        b = cd.enc(e['ja'])
        mc1, mc2, mc3 = e['c1'], e.get('c2', [255, 0]), e.get('c3', [255, 0])
        ib += struct.pack('<4H10B', e['x'], e['y'], e['w'], e['h'], mc1[0], mc1[1], mc2[0], mc2[1], mc3[0], mc3[1], e.get('scale', 1), e.get('left', 0) | (2 if e.get('bold') else 0) | (4 if e.get('dith') else 0) | (8 if e.get('need3') else 0), e.get('col', 0), e.get('first', 0)) + bytes(bits) + struct.pack('<H', len(b)) + b
    secs.append(sec('I', ib))
    gsec, missing = cd.glyph_section()
    secs.insert(0, sec('G', gsec))
    blob = b'QFJ1' + struct.pack('<I', len(secs)) + b''.join(secs)
    os.makedirs(T('build'), exist_ok=True)
    open(T('build', 'patch.bin'), 'wb').write(blob)
    json.dump({k: list(v) for k, v in cd.map.items()}, open(T('build', 'codemap.json'), 'w', encoding='utf-8'), ensure_ascii=False)
    for g, (d, n) in stats.items(): print('%s: %d / %d translated' % (g, d, n))
    print('glyphs', len(cd.order), 'blob', len(blob), 'bytes')
    if missing: print('missing glyphs:', ''.join(missing))
    for e in errors[:40]: print('ERR', e)
    if errors: print(len(errors), 'errors')


if __name__ == '__main__':
    main()
