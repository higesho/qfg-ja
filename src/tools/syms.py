# python tools/syms.py EXE OUT : dump the Sierra interpreter symbol table (each record: u16 off, u16 seg, u16 ?, u8 len, name)
import sys, re, struct
d = open(sys.argv[1], 'rb').read()
out = []
for m in re.finditer(rb'([\x02-\x30])(_[A-Za-z0-9_]+)', d):
    L = m.group(1)[0]; n = m.group(2)
    if len(n) < L: continue
    p = m.start() - 6
    off, seg, z = struct.unpack_from('<HHH', d, p)
    out.append((seg, off, n[:L].decode()))
out = sorted(set(out))
open(sys.argv[2], 'w').write('\n'.join('%04x:%04x %s' % s for s in out) + '\n')
print(len(out))
