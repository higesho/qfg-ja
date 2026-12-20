# python tools/disx.py EXE SYMS NAME [len]  : disassemble a function from an MZ exe using a seg:off symbol list
import sys, capstone, struct
exe = open(sys.argv[1], 'rb').read()
hdr = struct.unpack_from('<H', exe, 8)[0] * 16
syms = {}
for l in open(sys.argv[2]):
    a, n = l.split()
    s, o = a.split(':')
    syms[n] = (int(s, 16), int(o, 16))
inv = {}
for n, (s, o) in syms.items(): inv[(s, o)] = n
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_16)
for name in sys.argv[3].split(','):
    s, o = syms[name]
    ln = int(sys.argv[4], 16) if len(sys.argv) > 4 else 0x100
    base = hdr + s * 16
    print('==== %s %04x:%04x file %x' % (name, s, o, base + o))
    for ins in md.disasm(exe[base + o:base + o + ln], o):
        n = inv.get((s, ins.address))
        if n and ins.address != o: print('---- ' + n)
        print('%04x: %-16s %s %s' % (ins.address, ins.bytes.hex(), ins.mnemonic, ins.op_str))
        if ins.mnemonic in ('ret', 'retf') and ln == 0x100: pass
