# 16 ドット表示の後の出力の画面（試験版の DLL が dump.req を見て out.bin に書く）を PNG にする
#   QF_GAME=QG4 python -I tools/outshot.py NAME   -> capture/NAME.png
import os, sys, time, struct
from PIL import Image
D = os.path.join(os.environ['LOCALAPPDATA'], 'QFG_JP', os.environ.get('QF_GAME', 'QG1'))
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
ob = os.path.join(D, 'out.bin')
if os.path.exists(ob): os.remove(ob)
open(os.path.join(D, 'dump.req'), 'w').close()
t = time.time()
while os.path.exists(os.path.join(D, 'dump.req')):
    if time.time() - t > 10: raise SystemExit('timeout (hires off?)')
    time.sleep(0.05)
time.sleep(0.2)
b = open(ob, 'rb').read()
w, h = struct.unpack_from('<2i', b, 0)
im = Image.frombuffer('RGBX', (w, h), b[8:8 + w * h * 4], 'raw', 'BGRX', 0, 1).convert('RGB')
out = os.path.join(ROOT, 'capture', sys.argv[1] + '.png')
im.save(out)
print(out)
