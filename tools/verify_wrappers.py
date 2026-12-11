# For each name=sm2addr:usmaddr, check that the first call in the SM2 wrapper and in the USM candidate go to
# functions that themselves match (64 masked bytes, unique)
import sys,struct,re,capstone
sys.path.insert(0,sys.argv[1]); from xref import load
ds,ss=load(sys.argv[2]); du,su=load(sys.argv[3])
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_32)
def off(s,va):
    for n,v,vs,raw,rs in s:
        if v<=va<v+rs: return raw+va-v
def first_call(d,s,va):
    o=off(s,va)
    for i in md.disasm(d[o:o+0x80],va):
        if i.mnemonic=='call' and i.op_str.startswith('0x'): return int(i.op_str,16)
        if i.mnemonic in('ret','jmp'): return None
def mask(b):
    out=b'';i=0
    while i<len(b):
        if i+4<=len(b) and 0x10000<=struct.unpack_from('<I',b,i)[0]<0x600000: out+=b'....';i+=4;continue
        if b[i] in(0xE8,0xE9) and i+5<=len(b): out+=re.escape(b[i:i+1])+b'....';i+=5;continue
        out+=re.escape(b[i:i+1]);i+=1
    return out
def match(va):
    o=off(ss,va); p=re.compile(mask(ds[o:o+64]),re.S); hits=[]
    for n,v,vs,raw,rs in su:
        if n in('.rdata','.data'): continue
        hits+=[v+m.start() for m in p.finditer(du[raw:raw+rs])]
    return hits
for arg in sys.argv[4:]:
    name,rest=arg.split('='); a,b=[int(x,16) for x in rest.split(':')]
    cs,cu=first_call(ds,ss,a),first_call(du,su,b)
    hits=match(cs) if cs else []
    ok = cs is not None and cu in hits
    print('%-36s sm2 %06X->%s usm %06X->%s callee-match %s => %s'%(name,a,hex(cs) if cs else None,b,hex(cu) if cu else None,[hex(h) for h in hits][:3],'OK' if ok else 'CHECK'))
