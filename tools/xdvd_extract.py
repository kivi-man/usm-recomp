# Extract a folder (recursively) from an Xbox disc image (XDVDFS; redump images have the game partition at 0x18300000)
# usage: python -I xdvd_extract.py <iso> <folder name in the root, or "." for all> <out dir>
import struct,sys,os
iso,want,out=sys.argv[1:4]; f=open(iso,'rb'); size=os.path.getsize(iso)
base=None
for b in (0,0x18300000,0xFD90000,0x2080000):
    if b+0x10000+20>size: continue
    f.seek(b+0x10000)
    if f.read(20)==b'MICROSOFT*XBOX*MEDIA': base=b;break
f.seek(base+0x10000+20); root_sec,root_size=struct.unpack('<II',f.read(8))
def entries(sec,sz):
    out=[]; stack=[0]
    if sz==0: return out
    while stack:
        o=stack.pop()
        f.seek(base+sec*2048+o*4); h=f.read(14)
        if len(h)<14: continue
        l,r,s,n,a,nl=struct.unpack('<HHIIBB',h)
        if l==0xFFFF: continue
        out.append((f.read(nl).decode('latin1'),s,n,a))
        if l: stack.append(l)
        if r: stack.append(r)
    return out
def save(name,s,n,a,dst):
    p=os.path.join(dst,name)
    if a&0x10:
        os.makedirs(p,exist_ok=True)
        for e in entries(s,n): save(*e,p)
    else:
        f.seek(base+s*2048); left=n
        with open(p,'wb') as o:
            while left:
                c=f.read(min(left,1<<24)); o.write(c); left-=len(c)
os.makedirs(out,exist_ok=True)
for e in entries(root_sec,root_size):
    if want=='.' or e[0].lower()==want.lower(): save(*e,out)
print('done')
