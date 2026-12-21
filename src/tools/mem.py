# テスト DLL に DOS のメモリ 1MB を吸い出させる: python -I tools/mem.py NAME  -> work/mem_NAME.bin（と mem.txt の中身を表示）
import os, sys, time, shutil
D = os.path.join(os.environ['LOCALAPPDATA'], 'QFG_JP', os.environ.get('QF_GAME', 'QG1'))   # 試験版の DLL は QF_GAME 別のフォルダに書く
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
for f in ('mem.bin', 'mem.txt'):
    p = os.path.join(D, f)
    if os.path.exists(p): os.remove(p)
open(os.path.join(D, 'mem.req'), 'w').write(os.environ.get('QF_MEMSZ', ''))   # 16 進の大きさ（既定 110000）
t = time.time()
while os.path.exists(os.path.join(D, 'mem.req')):
    if time.time() - t > 10: raise SystemExit('timeout')
    time.sleep(0.1)
out = os.path.join(ROOT, 'work', 'mem_%s.bin' % sys.argv[1])
shutil.copy(os.path.join(D, 'mem.bin'), out)
print(open(os.path.join(D, 'mem.txt')).read().strip(), '->', out)
