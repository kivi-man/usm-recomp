"""Rebuild the lost tail of Ultimate Spider-Man's default_final.xbe (.data from 0x59CAA0 to its raw end, and DOLBY).

On the disc, default_final.xbe's bytes from file offset 0x58C000 on are the start of default.xbe instead. The code is
intact (section digests match); the end of .data is not. Each lost word is taken from one of two donors:
  SM2:     Spider-Man 2 (same retail XDK 5849 libraries, same Treyarch engine): library and engine data
  release: the disc's intact default.xbe (same game source, debug libraries): the game's own data
A donor address for a lost word comes from code that references it: the bytes around each reference in USM are
found in the donor (immediates masked) and the donor's immediate there is the same variable. Each word uses the donor
with the closest such anchor at or below it (ties go to SM2 unless SM2 could not place a reference nearby). Pointers
in donor words are moved to USM by finding the bytes they point to in USM.
usage: python -I rebuild2.py <scratch with xref.py> <SM2 xbe> <release xbe> <final xbe> <lost_sm2.txt> <lost_rel.txt> <out>
"""
import sys,struct,hashlib,re,bisect
sc,smp,relp,usp,lost_sm,lost_rel,outp=sys.argv[1:8]
sys.path.insert(0,sc); from xref import load
def hdr(d):
    base=0x10000; n=struct.unpack_from('<I',d,0x11C)[0]; sh=struct.unpack_from('<I',d,0x120)[0]-base; r={}
    for i in range(n):
        o=sh+i*56; fl,va,vs,raw,rs,nm=struct.unpack_from('<IIIIII',d,o)
        r[d[nm-base:d.index(bytes(1),nm-base)].decode()]=(va,vs,raw,rs,bytes(d[o+36:o+56]))
    return r
du=bytearray(open(usp,'rb').read()); hu=hdr(du)
donors={}
for name,p,lp,lo,hi in (('sm2',smp,lost_sm,0xB2000,0xB5000),('rel',relp,lost_rel,-0x700000,-0x600000)):
    d=open(p,'rb').read(); pts=[]; unm=[]
    for line in open(lp):
        m=re.match(r'(0x[0-9a-f]+) -> (0x[0-9a-f]+|\?)',line)
        if not m: continue
        u=int(m.group(1),16)
        if m.group(2)=='?': unm.append(u); continue
        s=int(m.group(2),16)
        if lo<=u-s<=hi: pts.append((u,u-s))
    pts.sort(); donors[name]=dict(d=d,h=hdr(d),pts=pts,keys=[p[0] for p in pts],unm=set(unm))
# DOLBY from SM2 when it matches the header digest
va,vs,raw,rs,dg=hu['DOLBY']; h=donors['sm2']['h']['DOLBY']; blob=donors['sm2']['d'][h[2]:h[2]+h[3]]
if h[3]==rs and hashlib.sha1(struct.pack('<I',rs)+blob).digest()==dg: du[raw:raw+rs]=blob; print('DOLBY: exact (SM2)')
codes=('.text','D3D','D3DX','XGRPH','XMV','DSOUND','XNET','XPP')
def anchor(D,a):
    i=bisect.bisect_right(D['keys'],a)-1
    return (D['pts'][i] if i>=0 else D['pts'][0])
def sec_of(h,w):
    for n,(v,vs_,r,rs_,_) in h.items():
        if v<=w<v+vs_: return n
def maskb(b):
    out=b'';i=0
    while i<len(b):
        if i+4<=len(b):
            x=struct.unpack_from('<I',b,i)[0]
            if 0x10000<=x<0x1700000: out+=b'....';i+=4;continue
        if b[i] in (0xE8,0xE9) and i+5<=len(b): out+=re.escape(b[i:i+1])+b'....';i+=5;continue
        out+=re.escape(b[i:i+1]);i+=1
    return out
cache={}
def resolve(D,name,w):
    key=(name,w)
    if key in cache: return cache[key]
    d,h=D["d"],D["h"]; n=sec_of(h,w); r=None; is_text=False
    if n and w<h[n][0]+h[n][3]:
        v,vs_,raw_,rs_,_=h[n]; o=raw_+w-v
        targets=list(codes) if n in codes else [n]
        e=d.find(bytes(1),o)
        is_text=3<=e-o<128 and all(32<=c<127 for c in d[o:e]) and d[o-1] in (0,)
        if n in codes and not is_text:
            prev=d[o-1]; first=d[o]
            func_start=prev in (0xCC,0xC3,0x90) or (prev==0x00 and d[o-3]==0xC2) or (w%16==0 and first in (0x55,0x56,0x53,0x57,0x8B,0x83,0x6A,0x68,0xA1,0x33,0xB8,0x81,0x51,0xE9,0x64,0xD9,0xF3,0x8D,0x80,0x0F))
            if not func_start or first in (0xCC,0x90,0x00): cache[key]=None; return None
        for L in (() if is_text else (64,48,32,24,16) if n in codes else (128,64,32,24,16,12)):
            pat=re.compile(maskb(d[o:o+L]),re.S); hits=[]
            for tn in targets:
                tv,tvs,traw,trs,_=hu[tn]
                hits+=[tv+m.start() for m in pat.finditer(bytes(du[traw:traw+trs]))]
                if len(hits)>1: break
            if len(hits)==1: r=hits[0]; break
        if r is None and n=='.rdata':
            s0=d[o:d.index(bytes(1),o)+1]
            tv,tvs,traw,trs,_=hu['.rdata']; blob=bytes(du[traw:traw+trs])
            if len(s0)==1:  # an empty string: find it by the bytes after it
                pat=re.compile(re.escape(d[o:o+24]),re.S); hits=[m.start() for m in pat.finditer(blob)]
                if len(hits)==1: r=tv+hits[0]
                else:  # any read-only NUL byte serves: the game only compares against this pointer and reads ""
                    i=blob.find(b'string_hash_dictionary'+bytes(1)); r=tv+i+22
            else:
                hits=[i for i in range(len(blob)) if blob.startswith(s0,i) and (i==0 or blob[i-1]==0)]
                if len(hits)==1: r=tv+hits[0]
    if r is None and n and is_text:  # a C string anywhere (libraries keep their strings beside their code): the same text in USM
        v,vs_,raw_,rs_,_=h[n]; o=raw_+w-v; e=d.find(bytes(1),o)
        s0=d[o:e+1] if e>=0 else b''
        if len(s0)>=4 and all(32<=c<127 for c in s0[:-1]):
            hits=[]
            for tn,(tv,tvs,traw,trs,_) in hu.items():
                blob=bytes(du[traw:traw+trs]); i=blob.find(s0)
                while i>=0:
                    if i==0 or blob[i-1]==0: hits.append(tv+i)
                    i=blob.find(s0,i+1)
            if len(hits)==1: r=hits[0]
    if r is None and n:  # the exact bytes, unmasked, in any section
        v,vs_,raw_,rs_,_=h[n]; o=raw_+w-v
        Ls=(24,64,256) if is_text else (() if n in codes else (64,256))
        for L in Ls:
            want=d[o:o+L]; hits=[]
            for tn,(tv,tvs,traw,trs,_) in hu.items():
                blob=bytes(du[traw:traw+trs]); i=blob.find(want)
                while i>=0 and len(hits)<2: hits.append(tv+i); i=blob.find(want,i+1)
            if len(hits)==1: r=hits[0]; break
            if not hits: break
    cache[key]=r; return r
LO=0x59CAA0; dva,dvs,draw,drs,_=hu['.data']; HI=dva+drs
stats={'sm2':0,'rel':0}; left=[]
for a in range(LO,HI,4):
    cand=[]
    for name,D in donors.items():
        u,dl=anchor(D,a); cand.append((a-u,name,dl))
    cand.sort()
    pick=cand[0]
    if len(cand)>1 and cand[0][0]==cand[1][0]:
        near_unm=any(abs(a-x)<=0x20 for x in donors['sm2']['unm'])
        pick=[c for c in cand if c[1]==('rel' if near_unm else 'sm2')][0]
    def value(name,dl):
        D=donors[name]; s=a-dl
        sva,svs,sraw,srs,_=D['h']['.data']
        w=struct.unpack_from('<I',D['d'],sraw+s-sva)[0] if sva<=s<sva+srs-3 else 0
        # two small 16-bit numbers side by side (parser and sort tables) are data, not an address
        n=sec_of(D['h'],w) if w>=0x10000 and not ((w>>16)<0x200 and (w&0xFFFF)<0x200) else None
        if n=='.data':
            if 'rev' not in D:
                rp=sorted((x-y,y) for x,y in D['pts']); D['rev']={'pts':rp,'keys':[k for k,_ in rp]}
            u,dl2=anchor(D['rev'],w); w2=w+dl2
            return (w2,'ok') if dva<=w2<dva+dvs else (w,'fail')
        if n and ((w & 3)==0 or n in codes or n=='.rdata'):
            r=resolve(D,name,w)
            if r is not None: return r,'ok'
            return w,('fail' if (n in codes or n=='.rdata') else 'plain')
        return w,'plain'
    _,name,dl=pick
    w,st=value(name,dl)
    if st=='fail':
        other=[c for c in cand if c[1]!=name][0]
        w2,st2=value(other[1],other[2])
        if st2=='ok': w,st,name=w2,st2,other[1]
    stats[name]+=1
    if st=='fail': left.append((a,name,w))
    struct.pack_into('<I',du,draw+a-dva,w)
# second pass: a code or rdata pointer whose bytes matched nowhere takes the shift of the nearest resolved pointers of
# the same donor and section on both sides, when the two agree
still=[]
for a,name,w in left:
    n=sec_of(donors[name]['h'],w)
    if (n not in codes and n!=".rdata") or ((w & 0xFFFF)<0x100 and (w>>16)<0x100): still.append((a,name,w)); continue
    known=sorted((k[1],r) for k,r in cache.items() if k[0]==name and r is not None and sec_of(donors[name]['h'],k[1])==n)
    lo=[x for x in known if x[0]<w]; hi=[x for x in known if x[0]>w]
    if lo and hi and lo[-1][1]-lo[-1][0]==hi[0][1]-hi[0][0]:
        struct.pack_into('<I',du,draw+a-dva,w+lo[-1][1]-lo[-1][0]); print(' %08X %s %08X -> %08X by neighbours'%(a,name,w,w+lo[-1][1]-lo[-1][0]))
    else: still.append((a,name,w))
left=still
# the C library's math block: release has 0xC more bytes (a debug-library pointer) between the 0x173F control word
# and the "asin" name, so neither shift fits all of it. In USM's code: 0x5A0EE0 is read at 0x3D067A (0x173F),
# "asin" at 0x5A0EF4 by asin (0x3D0F9E), ceil (0x3D101E) loads its x87 control word from 0x5A0EFC (0x1B3F, as
# release 0xBEBC88 and SM2 0x4EEC30), "pow" follows at 0x5A0F08.
for a,v in ((0x5A0EE0,0x173F),(0x5A0EE4,0),(0x5A0EE8,0),(0x5A0EEC,0),(0x5A0EF0,0),(0x5A0EF4,0x6E697361),(0x5A0EF8,0),
            (0x5A0EFC,0x1B3F)):
    struct.pack_into('<I',du,draw+a-dva,v)
# two CRT table entries too short to match: their neighbours in the table are 0x70/0x90 apart as in SM2
for a,v in ((0x59D0A8,0x3B06A0),(0x59D0AC,0x3B06C0)): struct.pack_into('<I',du,draw+a-dva,v)
open(outp,'wb').write(du)
print('words from',stats,'unresolved pointer-like words (most are small constants)',len(left))
for a,name,w in left: print(' %08X %s %08X %s'%(a,name,w,sec_of(donors[name]['h'],w)))
