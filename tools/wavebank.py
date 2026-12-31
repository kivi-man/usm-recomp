import struct,glob,os,numpy as np,collections,pickle
"""Reads the game's wave banks (WAVEBK11, Xbox ADPCM): entries(file) gives number, name hash, flags, bytes, samples, offset, rate, data; decode(data, channels).
flags: low byte 5 ADPCM; 0x200 streamed, its offset counts from the start of the file, the others' from the word at 0x10; upper half set: stereo."""
R=os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),'dist-retail','assets','data','sound','')
STEP=[7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767]
IDX=[-1,-1,-1,-1,2,4,6,8]*2
DELTA=np.zeros((89,16),np.int32); NEXT=np.zeros((89,16),np.int32)
for i,q in enumerate(STEP):
    for c in range(16):
        d=q>>3
        if c&1:d+=q>>2
        if c&2:d+=q>>1
        if c&4:d+=q
        DELTA[i,c]=-d if c&8 else d; NEXT[i,c]=min(88,max(0,i+IDX[c]))
def decode(b,ch=1):
    """all blocks at once; a block 36*ch bytes, 64 samples a channel after the head"""
    n=len(b)//(36*ch); a=np.frombuffer(b[:n*36*ch],np.uint8).reshape(n,36*ch); out=np.zeros((n,64,ch),np.int32)
    for c in range(ch):
        h=a[:,4*c:4*c+4]; p=h[:,0].astype(np.int32)|(h[:,1].astype(np.int32)<<8); p=np.where(p>32767,p-65536,p); i=np.minimum(h[:,2].astype(np.int32),88)
        by=np.concatenate([a[:,4*ch+w*4*ch+4*c:4*ch+w*4*ch+4*c+4] for w in range(8)],1)
        for k in range(64):
            v=(by[:,k//2]>>(4*(k&1)))&15; p=np.clip(p+DELTA[i,v],-32768,32767); i=NEXT[i,v]; out[:,k,c]=p
    return out.reshape(-1,ch).astype(np.int16)
def entries(p):
    b=open(p,'rb').read(); assert b[:8]==b'WAVEBK11',p
    base=struct.unpack_from('<I',b,0x10)[0]; n=struct.unpack_from('<I',b,0x40)[0]
    for i in range(n):
        h,fl,size,smp,a,e,m,off,rate,z=struct.unpack_from('<10I',b,0x100+40*i); base=0 if fl&0x200 else struct.unpack_from('<I',b,0x10)[0]; yield i,h,fl,size,smp,off,rate,b[base+off:base+off+size]
if __name__=='__main__':
    all={}; fl=collections.Counter()
    for p in sorted(glob.glob(R+'**/*.WBK',recursive=True)):
        k=0
        for i,h,f,size,smp,off,rate,d in entries(p):
            fl[(f&255,f>>8&255,f>>16)]+=1; k+=1
            q=all.setdefault(h,dict(flags=f,rate=rate,size=size,smp=smp,at=[])); q['at'].append((os.path.basename(p),i))
        if os.path.getsize(p)>8e6: print(os.path.basename(p),k,os.path.getsize(p))
    print(len(all)); print(fl.most_common(30))
    pickle.dump(all,open('all.pkl','wb'))
