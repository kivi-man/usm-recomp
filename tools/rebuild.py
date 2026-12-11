# Rebuild default_final.xbe's lost tail (.data from 0x59CAA0, DOLBY) from Spider-Man 2's matching data
import sys,struct,hashlib,re,bisect
sc,smp,usp,outp=sys.argv[1:5]
sys.path.insert(0,sc); from xref import load
ds,ss=load(smp); du,su=load(usp); du=bytearray(du)
X='D:/ultimate spiderman recompile/xbox_extracted/default.xbe'
def hdr(d):
    base=0x10000; n=struct.unpack_from('<I',d,0x11C)[0]; sh=struct.unpack_from('<I',d,0x120)[0]-base; r={}
    for i in range(n):
        o=sh+i*56; fl,va,vs,raw,rs,nm=struct.unpack_from('<IIIIII',d,o)
        r[d[nm-base:d.index(b'\0',nm-base)].decode()]=(va,vs,raw,rs,bytes(d[o+36:o+56]))
    return r
hu=hdr(du); hs=hdr(ds)
def digest_ok(d,h): va,vs,raw,rs,dg=h; return hashlib.sha1(struct.pack('<I',rs)+bytes(d[raw:raw+rs])).digest()==dg
# DOLBY: try candidates whose bytes match the header digest
va,vs,raw,rs,dg=hu['DOLBY']
for name,d in (('SM2',ds),('USM release',open(X,'rb').read())):
    h=hdr(d)['DOLBY']; blob=d[h[2]:h[2]+h[3]]
    if h[3]==rs and hashlib.sha1(struct.pack('<I',rs)+blob).digest()==dg:
        du[raw:raw+rs]=blob; print('DOLBY restored exactly from',name); break
else: print('DOLBY: no exact source')
# .data tail
pts=[]
for line in open(sc+'/lost.txt'):
    m=re.match(r'(0x[0-9a-f]+) -> (0x[0-9a-f]+) d=([0-9a-f]+)',line)
    if m:
        u,s,dl=int(m.group(1),16),int(m.group(2),16),int(m.group(3),16)
        if 0xB2000<=dl<=0xB5000: pts.append((u,dl))
pts.sort(); keys=[p[0] for p in pts]
def delta_for(u):
    i=bisect.bisect_right(keys,u)-1; return pts[max(i,0)][1]
LO=0x59CAA0; dva,dvs,draw,drs,_=hu['.data']; HI=dva+drs
sva,svs,sraw,srs,_=hs['.data']
skeys=sorted((s,dl) for (u,dl) in [(u,dl) for u,dl in pts] for s in [u-dl])
sk=[k for k,_ in skeys]
def map_sm2(v):  # SM2 .data tail address to USM
    i=bisect.bisect_right(sk,v)-1; return v+skeys[max(i,0)][1]
unres={}
for a in range(LO,HI,4):
    s=a-delta_for(a)
    w=struct.unpack_from('<I',ds,sraw+s-sva)[0] if sva<=s<sva+srs-3 else 0
    if 0x4E8000<=w<sva+svs: w=map_sm2(w)
    elif 0x10000<=w<0x600000 and ((w&3)==0 or 0x11000<=w<0x44c2e0): unres[a]=w
    struct.pack_into('<I',du,draw+a-dva,w)
# resolve SM2 code / rdata pointers by matching their bytes in USM
codes=('.text','D3D','D3DX','XGRPH','XMV','DSOUND','XNET','XPP')
def sec_of(h,w):
    for n,(v,vs_,r,rs_,_) in h.items():
        if v<=w<v+rs_: return n
def maskb(b):
    out=b'';i=0
    while i<len(b):
        if i+4<=len(b):
            x=struct.unpack_from('<I',b,i)[0]
            if 0x10000<=x<0x600000: out+=b'....';i+=4;continue
        if b[i] in (0xE8,0xE9) and i+5<=len(b): out+=re.escape(b[i:i+1])+b'....';i+=5;continue
        out+=re.escape(b[i:i+1]);i+=1
    return out
cache={}
def resolve(w):
    if w in cache: return cache[w]
    n=sec_of(hs,w); r=None
    if n:
        v,vs_,raw_,rs_,_=hs[n]; o=raw_+w-v
        targets=[n] if n not in codes else list(codes)
        for L in ((64,48,32,24,16) if n in codes else (32,24,16,12)):
            pat=re.compile(maskb(ds[o:o+L]),re.S); hits=[]
            for tn in targets:
                if tn not in hu: continue
                tv,tvs,traw,trs,_=hu[tn]
                hits+=[tv+m.start() for m in pat.finditer(bytes(du[traw:traw+trs]))]
                if len(hits)>1: break
            if len(hits)==1: r=hits[0]; break
    if r is None and n=='.rdata':
        s0=ds[o:ds.index(bytes(1),o)+1]
        if len(s0)>=4:
            tv,tvs,traw,trs,_=hu['.rdata']; blob=bytes(du[traw:traw+trs])
            hits=[i for i in range(len(blob)) if blob.startswith(s0,i) and (i%4==0) and (i==0 or blob[i-1]==0)]
            if len(hits)==1: r=tv+hits[0]
    cache[w]=r; return r
left={}
for a,w in unres.items():
    r=resolve(w)
    if r is not None: struct.pack_into('<I',du,draw+a-dva,r)
    else: left[a]=w
unres=left
open(outp,'wb').write(du)
print('wrote',outp,'unresolved pointer-like words:',len(unres))
for a,w in list(unres.items())[:60]:
    sec=[n for n,(v,vs_,r,rs_,_) in hs.items() if v<=w<v+vs_]
    print(' %08X <- SM2 %08X %s'%(a,w,sec))
# two CRT table entries whose bytes are too short to match: neighbours in the same table are 0x70/0x90 apart as in SM2
d2=bytearray(open(outp,'rb').read())
for a,v in ((0x59D0A8,0x3B06A0),(0x59D0AC,0x3B06C0)): struct.pack_into('<I',d2,draw+a-dva,v)
open(outp,'wb').write(d2)
