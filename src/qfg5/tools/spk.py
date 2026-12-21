import struct,sys
def spk(fn):
    f=open(fn,'rb');d=f.read(0x100000)
    ents=[struct.unpack_from('<II',d,0x10+i*8) for i in range(16)]
    out={}
    for t,o in ents:
        mg,sz,n,tag=struct.unpack_from('<IIII',d,o)
        L=[struct.unpack_from('<III',d,o+16+i*12) for i in range(n)]
        out[t]=L
    return out
if __name__=='__main__':
    for fn in sys.argv[1:]:
        f=open(fn,'rb')
        for t,L in spk(fn).items():
            if not L:continue
            f.seek(L[0][1]);h=f.read(32)
            print(fn,'type',t,'n',len(L),'ids',L[0][0],'..',L[-1][0],'tot',sum(x[2] for x in L),h[:16].hex(),h[:16])
