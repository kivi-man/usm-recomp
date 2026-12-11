import sys,struct,re,collections
sys.path.insert(0,sys.argv[1]); from xref import load
du,su=load(sys.argv[3]); ds,ss=load(sys.argv[2])
LO,HI=0x59CAA0,0x5A1C68
def codesecs(s,d):
    for n,v,vs,raw,rs in s:
        if n in ('.text','D3D','D3DX','XGRPH','XMV','DSOUND','XNET','XPP'): yield n,v,d[raw:raw+rs]
refs=collections.defaultdict(list)
for n,v,b in codesecs(su,du):
    for i in range(len(b)-3):
        w=struct.unpack_from('<I',b,i)[0]
        if LO<=w<HI+0x10: refs[w].append((n,v+i,i,b))
print('distinct targets',len(refs),'refs',sum(len(x) for x in refs.values()))
# map each ref via context match in SM2
smcode=list(codesecs(ss,ds))
mapping=collections.defaultdict(collections.Counter)
def mask(ctx):
    out=b'';i=0
    while i<len(ctx):
        if i+4<=len(ctx):
            w=struct.unpack_from('<I',ctx,i)[0]
            if 0x10000<=w<0x600000: out+=b'....';i+=4;continue
        out+=re.escape(ctx[i:i+1]);i+=1
    return out
for t,lst in sorted(refs.items()):
    for n,va,i,b in lst[:6]:
        for W in (16,10):
            pre=b[max(0,i-W):i]; post=b[i+4:i+4+W]
            p=re.compile(mask(pre)+b'(....)'+mask(post),re.S); hits=[]
            for sn,sv,sb in smcode:
                for m in p.finditer(sb): hits.append(struct.unpack('<I',m.group(1))[0])
            if len(hits)==1: mapping[t][hits[0]]+=1; break
ok=0
for t in sorted(refs):
    m=mapping.get(t)
    if m:
        ok+=1; best=m.most_common(1)[0][0]; print(hex(t),'->',hex(best),'d=%x'%(t-best),dict((hex(k),v) for k,v in m.items()) if len(m)>1 else '', len(refs[t]))
    else: print(hex(t),'-> ?', len(refs[t]))
print('mapped',ok,'of',len(refs))
