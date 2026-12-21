# 窓に入力を送る（前面に出さない）: python -I qg5/tools/wmsg.py PID cmd...
#   click X Y / rclick X Y / move X Y / key VK / char 文字列 / wait ms
import sys, ctypes, ctypes.wintypes as W, time
u = ctypes.windll.user32
pid = int(sys.argv[1]); found = []
@ctypes.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
def cb(h, l):
    p = W.DWORD(); u.GetWindowThreadProcessId(h, ctypes.byref(p))
    if p.value == pid and u.IsWindowVisible(h): found.append(h)
    return True
u.EnumWindows(cb, 0)
h = found[0]
P = u.PostMessageW
def lp(x, y): return (y << 16) | (x & 0xffff)
a = sys.argv[2:]; i = 0
while i < len(a):
    c = a[i]
    if c in ('click', 'rclick', 'move'):
        x, y = int(a[i+1]), int(a[i+2]); i += 3
        P(h, 0x200, 0, lp(x, y)); time.sleep(0.05)
        if c == 'click': P(h, 0x201, 1, lp(x, y)); time.sleep(0.1); P(h, 0x202, 0, lp(x, y))
        if c == 'rclick': P(h, 0x204, 2, lp(x, y)); time.sleep(0.1); P(h, 0x205, 0, lp(x, y))
    elif c == 'key':
        vk = int(a[i+1], 0); i += 2
        sc = u.MapVirtualKeyW(vk, 0)
        P(h, 0x100, vk, 1 | (sc << 16)); time.sleep(0.1); P(h, 0x101, vk, 1 | (sc << 16) | (3 << 30))
    elif c == 'char':
        for ch in a[i+1]: P(h, 0x102, ord(ch), 1); time.sleep(0.05)
        i += 2
    elif c == 'act':
        P(h, 0x1c, 1, 0); i += 1
    elif c == 'wait':
        time.sleep(int(a[i+1]) / 1000); i += 2
    else: raise SystemExit('?' + c)
    time.sleep(0.15)
