# 絵のボタンの字の範囲を探す: python -I tools/findlabels.py SRC X0 Y0 X1 Y1 [色,色,...]
#   work/src_SRC.bin の (X0,Y0)-(X1,Y1) の中で、字の色の点がある行のかたまりごとに x, y, w, h を出す
#   （横いっぱいに続く線や枠は除く）
import sys, os
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
src, x0, y0, x1, y1 = sys.argv[1], *map(int, sys.argv[2:6])
cols = set(map(int, sys.argv[6].split(','))) if len(sys.argv) > 6 else {58, 56, 21}
b = open(os.path.join(ROOT, 'work', 'src_%s.bin' % src), 'rb').read()


def pts(y):
    xs = [x for x in range(x0, x1) if b[y * 320 + x] in cols]
    # 枠の線: その行の点が範囲の 6 割を超える。左右の縦線: 範囲の端から 3 点以内
    if len(xs) > (x1 - x0) * 0.6: return []
    return [x for x in xs if x0 + 3 <= x < x1 - 3]


rows = [(y, pts(y)) for y in range(y0, y1)]
band = []
for y, xs in rows + [(y1, [])]:
    if xs: band.append((y, xs))
    elif band:
        ys = [a for a, _ in band]; allx = [x for _, l in band for x in l]
        if len(band) >= 5:
            print('x %d y %d w %d h %d' % (min(allx), ys[0], max(allx) - min(allx) + 1, ys[-1] - ys[0] + 1))
        band = []
