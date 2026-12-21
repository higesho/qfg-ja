# リリース版の確認用: プロセス番号の窓を PrintWindow で撮る（前面に出さない）: python -I tools/pidshot.py PID 名前
import sys, ctypes, ctypes.wintypes as W
from PIL import Image
u = ctypes.windll.user32; g = ctypes.windll.gdi32
pid = int(sys.argv[1]); found = []
@ctypes.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
def cb(h, l):
    p = W.DWORD(); u.GetWindowThreadProcessId(h, ctypes.byref(p))
    if p.value == pid and u.IsWindowVisible(h):
        found.append(h)
    return True
u.EnumWindows(cb, 0)
h = found[0]
buf = ctypes.create_unicode_buffer(256); u.GetWindowTextW(h, buf, 256); print('title', buf.value)
r = W.RECT(); u.GetClientRect(h, ctypes.byref(r)); w, hh = r.right, r.bottom
dc = u.GetDC(h); mdc = g.CreateCompatibleDC(dc); bm = g.CreateCompatibleBitmap(dc, w, hh); g.SelectObject(mdc, bm)
u.PrintWindow(h, mdc, 3)
class BIH(ctypes.Structure):
    _fields_ = [('biSize', W.DWORD), ('biWidth', W.LONG), ('biHeight', W.LONG), ('biPlanes', W.WORD), ('biBitCount', W.WORD),
                ('biCompression', W.DWORD), ('biSizeImage', W.DWORD), ('a', W.LONG), ('b', W.LONG), ('c', W.DWORD), ('d', W.DWORD)]
bi = BIH(ctypes.sizeof(BIH), w, -hh, 1, 32, 0, 0, 0, 0, 0, 0)
data = ctypes.create_string_buffer(w * hh * 4)
g.GetDIBits(mdc, bm, 0, hh, data, ctypes.byref(bi), 0)
Image.frombuffer('RGBA', (w, hh), data, 'raw', 'BGRA', 0, 1).convert('RGB').save('capture/%s.png' % sys.argv[2])
