#!/usr/bin/env python3
"""The suit painter: a page in the browser and this small program that keeps its files. Started by "Kostüm Boyama.bat".

  python tools/suit_painter/server.py [--port N] [--no-browser]

Listens on this computer alone (127.0.0.1) and answers only its own page. Projects: extracted/suit_painter/projects/<name>/,
each layer a PNG; suits for the game: dist-retail/assets/suits/<name>.suit. The game's own files are never written."""
import http.server, json, os, re, shutil, subprocess, sys, threading, time, urllib.parse, webbrowser
import numpy as np
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(os.path.dirname(HERE)); sys.path.insert(0, HERE)
import suitfile
DATA = os.path.join(ROOT, 'extracted', 'suit_painter'); MODELS, PROJECTS, EMBLEMS = (os.path.join(DATA, x) for x in ('models', 'projects', 'emblems'))
SUITS = os.path.join(ROOT, 'dist-retail', 'assets', 'suits')
PORT = int(sys.argv[sys.argv.index('--port') + 1]) if '--port' in sys.argv else 47811
TYPES = {'.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8', '.png': 'image/png', '.svg': 'image/svg+xml', '.json': 'application/json', '.jpg': 'image/jpeg'}
lock = threading.Lock(); state = dict(seen=time.time(), export='')

def slug(name):
    """a file name for a name a person gave"""
    s = name.translate(str.maketrans('çğıöşüÇĞİÖŞÜâîû', 'cgiosuCGIOSUaiu')); s = re.sub(r'[^A-Za-z0-9_-]+', '_', s).strip('_')[:48]
    return s + '_' if s.upper() in ('CON', 'PRN', 'AUX', 'NUL') else s or 'kostum'

def inside(base, *parts):
    p = os.path.realpath(os.path.join(base, *parts)); b = os.path.realpath(base)
    if p != b and not p.startswith(b + os.sep): raise PermissionError(parts)
    return p

def put(path, data):
    with open(path + '.tmp', 'wb') as f: f.write(data)
    os.replace(path + '.tmp', path)

def project(dir):
    """the newer of what was saved and what was kept by itself"""
    r = {}
    for k in ('project', 'autosave'):
        try: r[k] = json.load(open(f'{dir}/{k}.json', encoding='utf-8'))
        except (OSError, ValueError): r[k] = None
    return r

class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a): pass
    def answer(self, code, data=b'', type='application/json', cache=False):
        if not isinstance(data, bytes): data = json.dumps(data, ensure_ascii=False).encode()
        self.send_response(code); self.send_header('Content-Type', type); self.send_header('Content-Length', str(len(data)))
        self.send_header('Cache-Control', 'max-age=600' if cache else 'no-store'); self.send_header('X-Content-Type-Options', 'nosniff')
        self.send_header('Content-Security-Policy', "default-src 'self'; img-src 'self' blob: data:; style-src 'self' 'unsafe-inline'"); self.end_headers()
        if self.command != 'HEAD': self.wfile.write(data)
    def mine(self):
        """only this tool's own page may ask: no other site open in the browser"""
        ok = {f'127.0.0.1:{PORT}', f'localhost:{PORT}'}
        o = self.headers.get('Origin'); return self.headers.get('Host') in ok and (o is None or o.split('//')[-1] in ok)
    def file(self, path):
        if not os.path.isfile(path): return self.answer(404, b'', 'text/plain')
        self.answer(200, open(path, 'rb').read(), TYPES.get(os.path.splitext(path)[1].lower(), 'application/octet-stream'))
    def do_GET(self): self.go(self.get)
    def do_POST(self): self.go(self.post)
    def go(self, f):
        if not self.mine(): self.close_connection = True; return self.answer(403, b'', 'text/plain')
        state['seen'] = time.time()
        try:
            u = urllib.parse.urlsplit(self.path); f(urllib.parse.unquote(u.path), {k: v[0] for k, v in urllib.parse.parse_qs(u.query).items()})
        except (ConnectionError, BrokenPipeError): pass
        except PermissionError as e: self.answer(403, dict(error=str(e)))
        except Exception as e: self.answer(500, dict(error=f'{type(e).__name__}: {e}'))

    def get(self, p, q):
        if p == '/': return self.file(os.path.join(HERE, 'web', 'index.html'))
        if p == '/api/hello': return self.answer(200, dict(ok=True, ready=os.path.exists(f'{MODELS}/list.json')))
        if p == '/api/models': return self.file(f'{MODELS}/list.json')
        if p == '/api/projects':
            out = []
            for d in os.listdir(PROJECTS) if os.path.isdir(PROJECTS) else []:
                r = project(f'{PROJECTS}/{d}'); j = r['project'] or r['autosave']
                if j: out.append(dict(id=d, name=j['name'], model=j['model'], time=max(x['time'] for x in r.values() if x), saved=bool(r['project']),
                                      newer=bool(r['autosave'] and (not r['project'] or r['autosave']['time'] > r['project']['time'])), game=os.path.exists(f'{SUITS}/{d}.suit')))
            return self.answer(200, sorted(out, key=lambda x: -x['time']))
        if p == '/api/project': return self.answer(200, project(inside(PROJECTS, q['id'])))
        if p == '/api/emblems':
            own = [f'/emblems/{f}' for f in sorted(os.listdir(os.path.join(HERE, 'emblems')))]
            return self.answer(200, own + [f'/data/emblems/{f}' for f in sorted(os.listdir(EMBLEMS))] if os.path.isdir(EMBLEMS) else own)
        if p == '/api/pixels':                          # a layer's picture as plain bytes: a browser would spoil the colour under clear pixels
            im = Image.open(inside(PROJECTS, q['id'], q['file'])); return self.answer(200, im.convert('RGBA').tobytes(), 'application/octet-stream')
        if p.startswith('/data/'): return self.file(inside(DATA, p[6:]))
        if p.startswith('/emblems/'): return self.file(inside(os.path.join(HERE, 'emblems'), p[9:]))
        return self.file(inside(os.path.join(HERE, 'web'), p[1:]))

    def post(self, p, q):
        n = int(self.headers.get('Content-Length', 0)); body = self.rfile.read(n) if n < 700 << 20 else b''
        with lock:
            if p == '/api/new':                         # a folder of its own for a new project
                base = slug(q['name']); id = base; i = 2
                while os.path.exists(f'{PROJECTS}/{id}') or os.path.exists(f'{SUITS}/{id}.suit'): id = f'{base}_{i}'; i += 1
                os.makedirs(f'{PROJECTS}/{id}'); return self.answer(200, dict(id=id))
            if p == '/api/pixels':
                s = int(q['size']); px = np.frombuffer(body, np.uint8).reshape(s, s, 4); f = slug(q['file']) + '.png'; to = inside(PROJECTS, q['id'], f)
                Image.fromarray(px, 'RGBA').save(to + '.tmp', 'PNG', compress_level=1); os.replace(to + '.tmp', to); return self.answer(200, dict(file=f))
            if p == '/api/save':
                dir = inside(PROJECTS, q['id']); j = json.loads(body); j['time'] = time.time(); auto = q.get('auto') == '1'
                put(f'{dir}/{"autosave" if auto else "project"}.json', json.dumps(j, ensure_ascii=False, indent=1).encode())
                if not auto and os.path.exists(f'{dir}/autosave.json'): os.remove(f'{dir}/autosave.json')
                used = {f for r in project(dir).values() if r for l in r['layers'] for f in (l.get('file'), l.get('finish'))}
                for f in os.listdir(dir):               # layers' pictures nothing names any more
                    if re.fullmatch(r'layer_\w+\.png', f) and f not in used: os.remove(f'{dir}/{f}')
                return self.answer(200, dict(time=j['time']))
            if p == '/api/thumb': put(inside(PROJECTS, q['id'], 'thumb.png'), body); return self.answer(200, {})
            if p == '/api/modelthumb': put(inside(MODELS, q['id'], 'thumb.png'), body); return self.answer(200, {})
            if p == '/api/delete':                      # kept in a folder beside, not thrown away
                src = inside(PROJECTS, q['id']); os.makedirs(f'{DATA}/deleted', exist_ok=True)
                if src == os.path.realpath(PROJECTS): raise PermissionError(q['id'])
                shutil.move(src, f'{DATA}/deleted/{q["id"]}_{int(time.time())}'); return self.answer(200, {})
            if p == '/api/ungame':
                f = inside(SUITS, slug(q['id']) + '.suit')
                if os.path.exists(f): os.remove(f)
                return self.answer(200, {})
            if p == '/api/emblem':
                os.makedirs(EMBLEMS, exist_ok=True); im = Image.open(__import__('io').BytesIO(body)); im = im.convert('RGBA'); im.thumbnail((2048, 2048))
                f = f'benim_{slug(os.path.splitext(q["name"])[0])}_{int(time.time()) % 100000}.png'; im.save(f'{EMBLEMS}/{f}'); return self.answer(200, dict(url=f'/data/emblems/{f}'))
        if p == '/api/export':
            s = int(q['size']); a = np.frombuffer(body, np.uint8, s * s * 8).reshape(2, s, s, 4); icon = body[s * s * 8:]
            model = q['model']; to = inside(SUITS, slug(q['id']) + '.suit')
            size = suitfile.write(to, q['name'], inside(MODELS, model), a[0], a[1], icon if len(icon) == 65536 else None)
            return self.answer(200, dict(file=os.path.relpath(to, ROOT).replace('\\', '/'), size=size, ready=game_ready()))
        self.answer(404, {})

def game_ready():
    """does the installed game show painted suits in its costume page? (src/retail/costume_page.cpp)"""
    try: return b'costume page: ' in open(os.path.join(ROOT, 'dist-retail', 'UltimateSpiderManRetail.exe'), 'rb').read()
    except OSError: return False

class Server(http.server.ThreadingHTTPServer): allow_reuse_address = False; daemon_threads = True    # on Windows two could share the port

def main():
    try: srv = Server(('127.0.0.1', PORT), Handler)
    except OSError: srv = None                          # it runs already: only the page is opened
    if srv and not os.path.exists(f'{MODELS}/list.json'):
        print('Modeller oyundan çıkarılıyor, bir dakika kadar sürer...'); subprocess.run([sys.executable, os.path.join(HERE, 'extract.py')], cwd=ROOT)
    if '--no-browser' not in sys.argv:
        url = f'http://127.0.0.1:{PORT}/'
        edge = next((e for e in (os.path.expandvars(r'%ProgramFiles(x86)%\Microsoft\Edge\Application\msedge.exe'), os.path.expandvars(r'%ProgramFiles%\Google\Chrome\Application\chrome.exe')) if os.path.exists(e)), None)
        subprocess.Popen([edge, f'--app={url}', '--window-size=1600,950']) if edge else webbrowser.open(url)
    if not srv: return
    if '--no-browser' not in sys.argv:                  # ends by itself some minutes after the page was closed (it says hello twice a minute)
        def watch():
            while time.time() - state['seen'] < 300: time.sleep(10)
            srv.shutdown()
        threading.Thread(target=watch, daemon=True).start()
    srv.serve_forever()

if __name__ == '__main__': main()
