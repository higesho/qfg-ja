import struct,sys
def dec(b):
    b=bytearray(b);n=len(b)//4
    for i in range(n):
        v=struct.unpack_from('<I',b,i*4)[0]^0x0f1acc1d
        v=((v>>15)|(v<<17))&0xffffffff
        struct.pack_into('<I',b,i*4,v)
    for i in range(n*4,len(b)):b[i]^=0xff
    return bytes(b)
def enc(b):
    b=bytearray(b);n=len(b)//4
    for i in range(n):
        v=struct.unpack_from('<I',b,i*4)[0]
        v=((v<<15)|(v>>17))&0xffffffff
        struct.pack_into('<I',b,i*4,v^0x0f1acc1d)
    for i in range(n*4,len(b)):b[i]^=0xff
    return bytes(b)
def parse(d):
    mg,ver,cnt=struct.unpack_from('<III',d,0);w=struct.unpack_from('<H',d,14)[0]
    p=16;recs=[]
    for k in range(cnt):
        h=d[p:p+32];p+=32
        if ver==3: pass
        nm=b''
        if struct.unpack_from('<I',h,0x1c)[0]:
            nm=d[p:p+13];p+=13
        na=struct.unpack_from('<h',h,0x10)[0];au=[]
        for j in range(na):au.append(d[p:p+13].split(b'\0')[0]);p+=13
        tl=struct.unpack_from('<i',h,0x18)[0];t=d[p:p+tl] if tl>0 else b'';p+=max(tl,0)
        fl=struct.unpack_from('<H',h,0x12)[0]
        if fl&4:t=dec(t)
        tail=d[p:p+4];p+=4
        recs.append(dict(h=h,nm=nm,au=au,t=t,fl=fl,tail=tail))
    return ver,cnt,w,recs,p
if __name__=='__main__':
    d=open(sys.argv[1],'rb').read()
    ver,cnt,w,recs,p=parse(d)
    print(ver,cnt,hex(w),p,len(d))
    for r in recs[:int(sys.argv[2]) if len(sys.argv)>2 else 40]:
        print(r['h'][:0x18].hex(),r['au'][:2],r['t'])
