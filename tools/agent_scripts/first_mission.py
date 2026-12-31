# first_mission.py DIR EXE RATE [KNOB=V ...]: plays the first mission (NEW GAME) through its comic cut scene and says
# whether the ESCAPE box came or the loading screen stayed. About 3 minutes; the fight sometimes takes too long. Pictures: DIR/agent/play.png
import sys,os,re,time,subprocess,shutil,glob
import numpy as np
from PIL import Image
D,EXE,RATE=sys.argv[1:4]; knobs=[k.split('=') for k in sys.argv[4:]]
E=dict(os.environ,USM_AGENT_SIZE='1280x720',USM_LOG_ALL='1')
def ag(*a): return subprocess.run([sys.executable,'tools/agent.py','--dir',D,*a],env=E,capture_output=True,text=True).stdout
if os.path.abspath(EXE)!=os.path.abspath(D+'/UltimateSpiderManRetail.exe'): shutil.copy(EXE,D+'/UltimateSpiderManRetail.exe')
s=open('dist-retail/settings.toml').read()
for k,v in (('width',1280),('height',720),('render_percent',100),('tex_2k','false'),('ui_4k','false'),('frame_rate',RATE),('performance_display',0),('vsync','false')): s=re.sub(rf'(?m)^{k} =.*',f'{k} = {v}',s)
open(D+'/settings.toml','w').write(s)
def log(): return max(glob.glob(D+'/logs/*.log'),key=os.path.getmtime)
def loads(): return [float(l[1:10]) for l in open(log(),errors='replace') if 'ULTIMATE_SPIDERMAN_EN' in l]
t0=time.time(); say=lambda *a: print(f'[{D} {RATE} {time.time()-t0:5.0f}]',*a,flush=True)
ag('start'); 
if knobs: ag('do',*[f'set {k} {v}' for k,v in knobs])
ag('do','wait 16','press start','wait 5','press down','wait .5','press a','wait 3','press a','wait 4','press start','wait 1','press a','wait 3','press start','wait 1','press a','wait 2')
n0=len(loads()); say('mission, loads',n0)
def look():
    ag('do','uishot v','wait .15'); return Image.open(D+'/agent/v.bmp').convert('RGB').resize((480,270))
FIGHT=["stick l 0 1 .6","press x","wait .3","press x","wait .3","press y","wait .6","hold a .5","wait .7","press x","wait .3","press x","wait .8"]
for i in range(5): ag('do',*FIGHT)
pics=[]; seen=0; end=''; T1=float(os.environ.get('T1','200')); turn=0
def fps(): return float(ag('status').split()[-1])
while time.time()-t0<T1 and not end:
    im=look(); pics.append(im); a=np.asarray(im).astype(int); r,gg,b=a[...,0],a[...,1],a[...,2]
    # the ESCAPE box: a big green one in the middle; the loading screen: 4 a second
    h=a[36:54,50:115]; hud=((h[...,1]>h[...,2]*1.5)&(h[...,1]>90)).mean()>.02
    if fps()<12: end='loading screen'; break
    box=a[95:165,170:310]
    if ((box[...,1]>box[...,2]*1.25)&(box[...,1]>90)).mean()>.42 and not hud: end='escape box'; break
    g=(gg>r*1.8)&(gg>b*1.3)&(gg>70); g[95:]=0; c=g.sum(0)
    if c.sum()>150: seen+=1; x=(c*np.arange(480)).sum()/c.sum(); d=(x-240)/240; ag('do',f'stick l {max(-1,min(1,d*1.2)):.2f} 1 1.4','press a','wait 1.5')
    elif not hud: ag('do','wait 1')   # the cut scene
    elif turn%4 and (a[28:58,425:470].min(-1)>200).mean()>.04: ag('do',*FIGHT); turn+=1
    else: ag('do',f'stick l {[-1,-1,1][turn%3]} {[.1,.6,.3][turn%3]} .7','press a','wait .8'); turn+=1
say('END:',end or 'time is up',loads()[n0:],ag('status').split()[2:]); t1=time.time(); fin=[]
if end=='loading screen':
    while time.time()-t1<40 and end: 
        fin.append(look()); time.sleep(3)
        if fps()>12: say('goes on after',round(time.time()-t1)); time.sleep(4); fin.append(look()); break
elif end:
    ag('do','press a','wait .6')
    for i in range(4): ag('do',*['press lt .12','wait .12','press rt .12','wait .12']*8); fin.append(look())
say('loads',loads(),ag('status').split()[2:]); ag('stop')
q=(pics[-8:]+fin)[:16]; o=Image.new('RGB',(1920,1080))
for i,im in enumerate(q): o.paste(im,(i%4*480,i//4*270))
o.save(D+'/agent/play.png')
