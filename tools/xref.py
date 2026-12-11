import struct,sys
def load(p):
    d=open(p,'rb').read()
    base=struct.unpack_from('<I',d,0x104)[0]; n=struct.unpack_from('<I',d,0x11C)[0]; sh=struct.unpack_from('<I',d,0x120)[0]-base
    secs=[]
    for i in range(n):
        o=sh+i*56
        fl,va,vs,raw,rs,nm=struct.unpack_from('<IIIIII',d,o)
        name=d[nm-base:d.index(b'\0',nm-base)].decode()
        secs.append((name,va,vs,raw,rs))
    return d,secs
def refs(p,val):
    d,secs=load(p); out=[]
    b=struct.pack('<I',val)
    for name,va,vs,raw,rs in secs:
        blob=d[raw:raw+rs]; i=blob.find(b)
        while i>=0: out.append((name,hex(va+i))); i=blob.find(b,i+1)
    return out
def sec(p):
    return load(p)[1]
if __name__=='__main__':
    p=sys.argv[1]
    if sys.argv[2]=='sec':
        for s in sec(p): print(s[0],hex(s[1]),hex(s[2]))
    else:
        for v in sys.argv[2:]:
            r=refs(p,int(v,16)); print(v,len(r),r[:12])
