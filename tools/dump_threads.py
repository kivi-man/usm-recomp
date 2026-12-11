# For each thread in a full minidump: RIP and the return addresses on its stack that fall in the exe, as exe RVAs
import struct,sys
d=open(sys.argv[1],'rb').read(); exe=sys.argv[2].lower()
n,dirr=struct.unpack_from('<II',d,8)
streams={}
for i in range(n):
    t,size,rva=struct.unpack_from('<III',d,dirr+i*12); streams[t]=(size,rva)
# modules
size,rva=streams[4]; cnt=struct.unpack_from('<I',d,rva)[0]; base=None
for j in range(cnt):
    o=rva+4+j*108; b,sz=struct.unpack_from('<QI',d,o); nr=struct.unpack_from('<I',d,o+20)[0]
    ln=struct.unpack_from('<I',d,nr)[0]; name=d[nr+4:nr+4+ln].decode('utf-16le')
    if name.lower().endswith(exe): base,esz=b,sz
# memory64 list for stack reads
ranges=[]
if 9 in streams:
    ms,mr=streams[9]; nr_,baserva=struct.unpack_from('<QQ',d,mr); off=baserva
    for j in range(nr_):
        st,sz=struct.unpack_from('<QQ',d,mr+16+j*16); ranges.append((st,sz,off)); off+=sz
def read(a,l):
    for st,sz,o in ranges:
        if st<=a and a+l<=st+sz: return d[o+a-st:o+a-st+l]
    return None
size,rva=streams[3]; cnt=struct.unpack_from('<I',d,rva)[0]
for j in range(cnt):
    o=rva+4+j*48
    tid,_,_,_,teb=struct.unpack_from('<IIIIQ',d,o)
    st_start,st_size,st_rva=struct.unpack_from('<QII',d,o+24)
    csize,crva=struct.unpack_from('<II',d,o+40)
    rip=struct.unpack_from('<Q',d,crva+0xF8)[0]; rsp=struct.unpack_from('<Q',d,crva+0x98)[0]
    stack=d[st_rva:st_rva+st_size]; rets=[]
    for k in range(0,len(stack)-7,8):
        v=struct.unpack_from('<Q',stack,k)[0]
        if base<=v<base+esz: rets.append(v-base)
    inexe = base<=rip<base+esz
    print('tid %d rip %s rets %s'%(tid, hex(rip-base) if inexe else hex(rip), ' '.join(hex(r) for r in rets[:40])))
