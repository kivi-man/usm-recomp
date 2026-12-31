# films_hd.py FROM TO [NAME ...]: the upscaled films (Bink .dat files the player has) as TO/<XMV name>.mp4, for
# sdk/runtime/app/films_hd.cpp. H.264 without sound. Picture i of the MP4 is what the game's own XMV shows at its frame i:
# `shift` pictures are left out at the start (or the first one is held, when negative). The .dat pictures have 6 black
# columns on each side, 4:3 is what lies between. Needs ffmpeg with libx264. NOTES.md, "Upscaled films".
import os, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

N, P = '30000/1001', '30'
FILMS = {  # XMV name: (file, shift, rate, every nth picture)
    'S01_FaPr_IGC1': ('S01_FaPr_IGC1', 1, N, 1),
    'S08_ClTr_IGC2': ('S08_ClTr_IGC2', 0, N, 1),
    'S13_FnBt_IGC2': ('S13_FnBt_IGC2', 0, N, 1),
    'V08_ElFn_IGC1': ('V08_ElFn_IGC1', 0, P, 1),
    'V08_ElFn_IGC3': ('V08_ElFn_IGC3', 1, P, 1),
    'V09_IGC1_03and4': ('V09_IGC1_03and4', 0, N, 1),
    'Marvel_Logo': ('mlogonosound', 1, N, 1),
    'Treyarch_Logo': ('Treyarch_USM_logo', -3, N, 1),
    'Activision': ('ATVI spin logo 640 none', -4, N, 2),  # another cut, 60 a second; the logo comes at the same time
}


def make(name):
    file, shift, rate, step = FILMS[name]
    f = []
    if step > 1: f.append(f"select='not(mod(n,{step}))'")
    if shift > 0: f.append(f'trim=start_frame={shift}')
    f.append(f'settb=1001/30000,setpts=N' if rate == N else 'settb=1/30,setpts=N')
    if shift < 0: f.append(f'tpad=start={-shift}:start_mode=clone')
    f.append('crop=1428:1072:6:0,setsar=1')
    out = os.path.join(sys.argv[2], name + '.mp4')
    subprocess.run(['ffmpeg', '-y', '-v', 'error', '-i', os.path.join(sys.argv[1], file + '.dat'), '-an', '-vf', ','.join(f),
                    '-r', rate, '-c:v', 'libx264', '-preset', 'medium', '-crf', '17', '-bf', '0', '-g', '30', '-pix_fmt', 'yuv420p',
                    '-threads', '4', '-color_range', 'tv', '-colorspace', 'smpte170m', '-color_primaries', 'smpte170m',
                    '-color_trc', 'smpte170m', '-movflags', '+faststart', out],
                   check=True, creationflags=getattr(subprocess, 'BELOW_NORMAL_PRIORITY_CLASS', 0))
    print(name, os.path.getsize(out) >> 20, 'MB', flush=True)


if __name__ == '__main__':
    os.makedirs(sys.argv[2], exist_ok=True)
    with ThreadPoolExecutor(2) as p: list(p.map(make, sys.argv[3:] or FILMS))
