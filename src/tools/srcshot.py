# 拡大前の画面（色番号）を取る: python tools/srcshot.py NAME → work/src_NAME.bin（64000 + 色表 1024）と capture/src_NAME.png
import os, sys, time, struct
from PIL import Image
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
D = os.path.join(os.environ['LOCALAPPDATA'], 'QFG_JP', os.environ.get('QF_GAME', 'QG1'))   # 試験版の DLL は QF_GAME 別のフォルダに書く
name = sys.argv[1]
out = os.path.join(D, 'src.bin')
if os.path.exists(out): os.remove(out)
open(os.path.join(D, 'src.req'), 'w').close()
for _ in range(100):
    if os.path.exists(out) and os.path.getsize(out) == 64000 + 1024: break
    time.sleep(0.1)
time.sleep(0.2)
b = open(out, 'rb').read()
open(os.path.join(ROOT, 'work', 'src_%s.bin' % name), 'wb').write(b)
lut = struct.unpack('<256I', b[64000:])
im = Image.new('RGB', (320, 200))
im.putdata([((lut[c] >> 16) & 255, (lut[c] >> 8) & 255, lut[c] & 255) for c in b[:64000]])
im.save(os.path.join(ROOT, 'capture', 'src_%s.png' % name))
print('ok')
