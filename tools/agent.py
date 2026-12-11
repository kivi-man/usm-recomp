"""usm-recomp agent driver: runs the retail exe in agent mode (USM_AGENT=1: off-screen window that never takes the
focus, no sound, no real controllers) and talks to it through <run dir>/agent/cmd.txt and out.txt. See AGENT.md.

  python tools/agent.py start [--dir dist-test] [--exe UltimateSpiderManRetail.exe] [--env K=V ...]
  python tools/agent.py do "press start" "wait 4" "press a" ...   one command each; "wait N" waits here
  python tools/agent.py run script.txt                            same, one command a line
  python tools/agent.py shot NAME                                 -> agent/NAME.png (printed)
  python tools/agent.py trace NAME                                -> agent/NAME.txt (one frame's draws)
  python tools/agent.py status | log [N] | stop
"""
import os, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
args = sys.argv[1:]
run_dir = os.path.join(ROOT, "dist-test")
if "--dir" in args:
    i = args.index("--dir"); run_dir = os.path.abspath(args[i + 1]); del args[i:i + 2]
A = os.path.join(run_dir, "agent")
os.makedirs(A, exist_ok=True)

def out_lines():
    try:
        return open(os.path.join(A, "out.txt"), encoding="utf-8", errors="replace").read().splitlines()
    except FileNotFoundError:
        return []

def send(line, wait_for=None, timeout=30):
    n = len(out_lines())
    with open(os.path.join(A, "cmd.txt"), "a", encoding="utf-8", newline="\n") as f:
        f.write(line + "\n")
    if not wait_for: return None
    t = time.time()
    while time.time() - t < timeout:
        for l in out_lines()[n:]:
            if wait_for in l or l.startswith("error"): return l
        if not alive(): return "error: game not running"
        time.sleep(0.1)
    return "error: timeout"

def pid():
    try: return int(open(os.path.join(A, "pid.txt")).read())
    except Exception: return None

def alive():
    p = pid()
    if not p: return False
    r = subprocess.run(["tasklist", "/FI", f"PID eq {p}", "/NH"], capture_output=True, text=True)
    return str(p) in r.stdout

def do(cmd):
    cmd = cmd.strip()
    if not cmd or cmd.startswith("#"): return
    w = cmd.split()
    if w[0] == "wait":
        time.sleep(float(w[1])); return
    if w[0] == "shot":
        name = w[1] if len(w) > 1 else f"shot_{int(time.time())}"
        r = send(f"shot {name}", "shot ", 30)
        if r and r.startswith("ok"):
            bmp = os.path.join(A, name + ".bmp")
            try:
                from PIL import Image
                png = os.path.join(A, name + ".png")
                Image.open(bmp).save(png); os.remove(bmp); print(png)
            except Exception:
                print(bmp)
        else: print(r)
        return
    if w[0] == "trace":
        name = w[1] if len(w) > 1 else f"trace_{int(time.time())}"
        r = send(f"trace {name}", " trace ", 30); print(r); return
    print(send(cmd, " ", 10))

if not args:
    print(__doc__); sys.exit(0)
c = args[0]
if c == "start":
    exe = "UltimateSpiderManRetail.exe"; env = dict(os.environ, USM_AGENT="1")
    rest = args[1:]
    while rest:
        if rest[0] == "--exe": exe = rest[1]; rest = rest[2:]
        elif rest[0] == "--env": k, v = rest[1].split("=", 1); env[k] = v; rest = rest[2:]
        else: rest = rest[1:]
    if alive(): print("already running, pid", pid()); sys.exit(0)
    for f in ("out.txt", "status.txt"):
        try: os.remove(os.path.join(A, f))
        except FileNotFoundError: pass
    # detached, no console, below normal priority; the exe itself keeps its window off screen and unfocused
    flags = 0x00000008 | 0x00000200 | 0x00004000  # DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP | BELOW_NORMAL_PRIORITY
    p = subprocess.Popen([os.path.join(run_dir, exe)], cwd=run_dir, env=env, creationflags=flags,
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    open(os.path.join(A, "pid.txt"), "w").write(str(p.pid))
    t = time.time()
    while time.time() - t < 60:
        if any(l.startswith("ready") for l in out_lines()): print("ready, pid", p.pid); sys.exit(0)
        if p.poll() is not None: print("exited", p.returncode); sys.exit(1)
        time.sleep(0.2)
    print("no ready line after 60 s, pid", p.pid)
elif c == "do":
    for cmd in args[1:]: do(cmd)
elif c == "run":
    for cmd in open(args[1], encoding="utf-8"): do(cmd)
elif c in ("shot", "trace"):
    do(" ".join(args))
elif c == "status":
    print("running" if alive() else "not running", pid())
    try: print(open(os.path.join(A, "status.txt")).read())
    except FileNotFoundError: pass
elif c == "log":
    n = int(args[1]) if len(args) > 1 else 30
    logs = sorted((os.path.getmtime(os.path.join(run_dir, "logs", f)), f) for f in os.listdir(os.path.join(run_dir, "logs")) if f.startswith("usm_"))
    if logs:
        print("".join(open(os.path.join(run_dir, "logs", logs[-1][1]), encoding="utf-8", errors="replace").readlines()[-n:]))
elif c == "stop":
    if alive():
        send("quit", "quit", 5)
        time.sleep(1)
        if alive(): subprocess.run(["taskkill", "/PID", str(pid()), "/F"], capture_output=True)
    print("stopped")
