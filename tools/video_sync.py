"""video_sync.py FILE [FPS]: when the white pictures and the tones of 'rectest' begin, second by second"""
import subprocess,sys,numpy as np,json
f=sys.argv[1]
fps=float(sys.argv[2]) if len(sys.argv)>2 else 60
v=np.frombuffer(subprocess.run(['ffmpeg','-v','error','-i',f,'-an','-vf','scale=16:9:flags=area','-pix_fmt','gray','-f','rawvideo','-'],capture_output=True).stdout,np.uint8).reshape(-1,144).min(1)
w=v>225; vs=[i/fps for i in range(1,len(w)) if w[i] and not w[i-1]]
print('flashes',len(vs))
n=len(json.loads(subprocess.run(['ffprobe','-v','error','-select_streams','a','-show_entries','stream=index','-of','json',f],capture_output=True,text=True).stdout)['streams'])
for t in range(n):
    a=np.abs(np.frombuffer(subprocess.run(['ffmpeg','-v','error','-i',f,'-map',f'0:a:{t}','-ac','1','-ar','48000','-f','f32le','-'],capture_output=True).stdout,np.float32))
    loud=a>0.05; on=[]; last=-1e9
    for i in np.flatnonzero(loud):
        if i-last>20000: on.append(i/48000)
        last=i
    d=[(min(on,key=lambda x:abs(x-s))-s)*1000 for s in vs] if on else []
    d=np.array([x for x in d if abs(x)<300])
    print('track',t,'tones',len(on),'after the flash, ms: first',np.round(d[:3],1),'last',np.round(d[-3:],1),'mean %.1f sd %.1f'%(d.mean(),d.std()) if len(d) else '')
