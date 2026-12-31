# play.py DIR SECONDS [K=V ...] (run from usm-recomp): new game through the first fight and its cut scenes; SKIP=1 skips them,
# OLD=1 the old, leaking answer (oldprotect). Prints the contiguous memory; pictures in DIR/agent/play.png. DIR as in AGENT.md.
import sys,os,re,time,subprocess,glob
from PIL import Image
D=sys.argv[1]; T=float(sys.argv[2]); envs=sys.argv[3:]
A=D+'/agent'; os.makedirs(A,exist_ok=True); os.makedirs(D+'/logs',exist_ok=True)
def ag(*a): return subprocess.run([sys.executable,'tools/agent.py','--dir',D,*a],capture_output=True,text=True,env=dict(os.environ,USM_AGENT_SIZE='640x360')).stdout
def cmd(*c):
    for x in c:
        if x.startswith('wait'): time.sleep(float(x.split()[1]))
        else: open(A+'/cmd.txt','a',newline='\n').write(x+'\n')
def log(): return max(glob.glob(D+'/logs/*.log'),key=os.path.getmtime)
def txt(): return open(log(),errors='replace').read()
t0=time.time(); say=lambda *a: print(f'[{D} {time.time()-t0:4.0f}]',*a,flush=True)
a=[]; 
for e in envs: a+=['--env',e]
ag('start',*a)
if os.environ.get('OLD')=='1': cmd('set oldprotect 1')
cmd('wait 13','press start','wait 5','press down','wait .5','press a','wait 3','press a')
while time.time()-t0<45 and 'IGC1.XMV' not in txt(): time.sleep(.2)
say('film', 'IGC1.XMV' in txt())
cmd('wait 3.6'); 
for _ in range(4):
    if re.search(r'film S01_FaPr_IGC1: (skipped|over)',txt()): break
    cmd('press start'); t1=time.time()
    while time.time()-t1<5 and not re.search(r'film S01_FaPr_IGC1: (skipped|over)',txt()): time.sleep(.2)
say('film gone'); cmd('wait 6')
tp=0
F=["press x","wait .25","press x","wait .25","press x","wait .25","press y","wait .5","hold a .4","wait .5","press x","wait .25","press x","wait .5"]
import numpy as np
pics=[]; turn=0; scenes=0; SK=os.environ.get('SKIP')=='1'
cmd('set sublog 1','set foehealth .03')
def running(): return (time.time()-os.path.getmtime(A+'/status.txt'))<4
def look():
    f=A+'/v.bmp'
    try: os.remove(f)
    except OSError: pass
    cmd('uishot v'); t1=time.time()
    while time.time()-t1<3:
        time.sleep(.08)
        try: return Image.open(f).convert('RGB').resize((480,270))
        except Exception: pass
    return Image.new('RGB',(480,270))
quiet=0
while time.time()-t0<T and running():
    im=look(); pics.append(im); a=np.asarray(im).astype(int); r,gg,b=a[...,0],a[...,1],a[...,2]
    h=a[36:54,50:115]; hud=((h[...,1]>h[...,2]*1.5)&(h[...,1]>90)).mean()>.02
    g=(gg>r*1.8)&(gg>b*1.3)&(gg>70); g[95:]=0; c=g.sum(0)
    box=a[95:165,170:310]; box=((box[...,1]>box[...,2]*1.25)&(box[...,1]>90)).mean()>.42
    g[34:56]=0; c=g.sum(0)
    if box: cmd('press a','wait .5'); quiet=0; continue
    if hud:
        quiet=0; tp+=1; cmd(f'set tpfoe {tp}','wait .12'); d=re.findall(r'foe at .*, (\S+) m',open(A+'/out.txt').read()); d=float(d[-1]) if d else 999
        if d<40: cmd(*F)
        elif c.sum()>150: x=(c*np.arange(480)).sum()/c.sum(); k=(x-240)/240; cmd(f'stick l {max(-1,min(1,k*1.2)):.2f} 1 1.4','press a','wait 1.5')
        else: cmd(f'stick l {[-1,-1,1][turn%3]} {[.1,.6,.3][turn%3]} .7','press a','wait .8'); turn+=1
    else:
        quiet+=1; cmd('wait .7')
        if quiet==3: say('scene',re.findall(r'memory: contiguous (\d+)',txt())[-1]); scenes+=1
        if SK and quiet==4: cmd('press a'); say('skip')
pics=pics[::max(1,len(pics)//30)]; pics=[p.resize((320,180)) for p in pics]; q=pics[:30]; o=Image.new('RGB',(320*6,180*5))
for k,im in enumerate(q): o.paste(im,(k%6*320,k//6*180))
o.save(A+'/play.png')
say(ag('status').replace('\n',' ')); say('mem',re.findall(r'memory: contiguous (\d+)',txt())); 
if os.environ.get('KEEP')!='1': ag('stop')
