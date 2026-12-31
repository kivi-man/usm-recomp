"""The bystanders' lines for "the night of his death" as WAV, measured, the likeliest first.
python tools/night_voices.py  -> extracted/olum_gecesi/sesler/ (the game's own recordings: never publish)"""
import os,sys,glob,wave,collections,numpy as np
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import wavebank as wb
R=os.path.dirname(os.path.dirname(os.path.abspath(__file__))); OUT=os.path.join(R,'extracted','olum_gecesi','sesler')
LINES={'watch':['WATCH OUT!','Watch out!','Look out!'],'omg':['OH MY GOD!'],'police':["I'm calling the police!"],'name':['Spider-Man!',"It's Spider-Man!"],'help':['Oh my god, help me! Someone help me!'],'what':["What's happening?"]}
want={}
for n,l in enumerate(open(os.path.join(R,'dist-retail','assets','subtitles.tsv'),encoding='utf-8'),1):
    p=l.rstrip('\n').split('\t')
    if len(p)<5: continue
    for k,v in LINES.items():
        if p[4] in v: want.setdefault(int(p[0],16),(k,n,p[4]))
got={}; bank=collections.defaultdict(set)
for p in sorted(glob.glob(wb.R+'**/*.WBK',recursive=True)):
    for i,h,f,size,smp,off,rate,d in wb.entries(p):
        if h in want:
            bank[h].add(os.path.basename(p)[:-4])
            if h not in got and len(d)>=min(size,72):
                ch=2 if f>>16 else 1; got[h]=(rate,wb.decode(d,ch)[:smp or None].mean(1) if (f&255)==5 else None,f)
def pitch(x,r):
    out=[]; n=int(r*0.04)
    for i in range(0,len(x)-2*n,n//2):
        s=x[i:i+2*n]; s=s-s.mean(); e=(s**2).mean()
        if e<0.1*(x**2).mean(): continue
        a=np.fft.irfft(abs(np.fft.rfft(s,4*n))**2)[:2*n]; lo,hi=int(r/600),int(r/75); k=lo+a[lo:hi].argmax()
        if a[k]>0.45*a[0]: out.append((r/k))
    return (np.median(out),np.percentile(out,90)) if out else (0,0)
rows=[]
for h,(k,n,t) in want.items():
    if h not in got or got[h][1] is None: print('missing',hex(h),t); continue
    rate,x,f=got[h]; x=x/32768; e=np.sqrt(np.convolve(x**2,np.ones(rate//20)/(rate//20),'same')); on=np.where(e>e.max()*0.06)[0]
    med,top=pitch(x,rate); S=abs(np.fft.rfft(x))**2; fr=np.fft.rfftfreq(len(x),1/rate)
    rows.append(dict(k=k,n=n,h=h,t=t,rate=rate,x=x,s=(on[-1]-on[0])/rate,db=20*np.log10(np.sqrt((x**2).mean())+1e-9),med=med,top=top,br=(S[fr>2000].sum()/S.sum()),bank=sorted(bank[h])))
if __name__=='__main__':
    for k in LINES:
        print('##',k)
        for r in sorted((r for r in rows if r['k']==k),key=lambda r:-r['top']): print('%5d %08X %5d Hz %.2f s %6.1f dB pitch %4.0f top %4.0f bright %.2f %-18s %s'%(r['n'],r['h'],r['rate'],r['s'],r['db'],r['med'],r['top'],r['br'],r['t'],','.join(r['bank'])[:60]))
    # the choice for the user: at most six a line, the best guess first; as they were recorded
    BEST={'watch':[2046,2060,2045,2048,2061,2054],'omg':[2286,2283,2281,2287,2285,2284],'police':[4391,4392],'name':[4019,4018,4020,717,4565,718],'help':[6646,6647]}
    NAME={'watch':'1_dikkat_et','omg':'2_aman_tanrim','police':'3_polisi_ariyorum','name':'4_orumcek_adam','help':'5_yardim_edin'}
    IN_SCENE={2046,2286,4392,4019}; os.makedirs(OUT,exist_ok=True); by={r['n']:r for r in rows}; note=[]
    for k,l in BEST.items():
        for i,n in enumerate(l,1):
            r=by[n]; f='%s_%d_satir%d.wav'%(NAME[k],i,n); y=np.clip(r['x']*32768,-32768,32767).astype('<i2')
            with wave.open(os.path.join(OUT,f),'wb') as w: w.setnchannels(1); w.setsampwidth(2); w.setframerate(r['rate']); w.writeframes(y.tobytes())
            note.append('%-38s %-36s %.2f sn  %5.1f dB  ses yuksekligi %3.0f Hz%s'%(f,r['t'],r['s'],r['db'],r['med'],'  <- sahnede simdi bu' if n in IN_SCENE else ''))
    open(os.path.join(OUT,'liste.txt'),'w',encoding='utf-8').write('\n'.join(note)+'\n'); print('\n'.join(note))
