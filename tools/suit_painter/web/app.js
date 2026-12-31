import { Engine, rgb, sub, dot, cross, dist, norm } from './engine.js';
import { T, GAME, OWN, TOOLS } from './texts.js';

const $ = (q) => document.querySelector(q), el = (tag, o = {}, ...kids) => { const e = Object.assign(document.createElement(tag), o); e.append(...kids); return e; };
const store = (k, v) => { try { if (v === undefined) return JSON.parse(localStorage.getItem('kostum.' + k)); localStorage.setItem('kostum.' + k, JSON.stringify(v)); } catch { /* private window */ } return null; };
let lang = store('lang') ?? 0; const t = (k) => T[k][lang];
const S = { tool: 'brush', r: .03, hard: .85, opacity: 1, limit: false, what: 'part', tolerance: .12, angle: 0, eSize: .22, tint: true, flip: true, centre: true, emblem: null, project: null, mat: { ...OWN[0] }, chosen: OWN[0], colours: store('colours') ?? ['#d8323a', '#8e1420', '#1d3f9a', '#4f86ff', '#0c0c10', '#f2f2ee', '#ffd23a', '#2fb35a', '#7b3fc4', '#35e0ff'] };
const canvas = $('#view'); let E; try { E = new Engine(canvas); } catch (e) { document.body.textContent = 'WebGL2 yok / missing: ' + e.message; throw e; }
let ring = null, last = null, hover = null, dirtySince = 0, saving = null;

// ---------------------------------------------------------------- server
async function api(path, body, raw) { let r; try { r = await fetch('/api/' + path, body === undefined ? {} : { method: 'POST', body: raw || typeof body === 'string' ? body : JSON.stringify(body) }); } catch { note(t('lost'), 9000); throw new Error(t('lost')); }
  const j = await r.json(); if (!r.ok) throw new Error(j.error || r.status); return j; }
let noteTimer; function note(text, ms = 3500) { const n = $('#note'); n.textContent = text; n.classList.add('show'); clearTimeout(noteTimer); noteTimer = setTimeout(() => n.classList.remove('show'), ms); }
async function busy(text, f) { const b = $('#busy'); b.hidden = false; b.lastChild.textContent = text; await new Promise((r) => setTimeout(r, 30)); try { return await f(); } catch (e) { console.error(e); note(t('error') + e.message, 9000); } finally { b.hidden = true; } }
function status() { const s = $('#saved'); s.textContent = saving ? t('saving') : dirtySince ? t('unsaved') : S.project?.auto ? t('autosaved') : t('savedNow'); }
function touched() { if (!dirtySince) dirtySince = Date.now(); if (S.project) S.project.auto = false; status(); }

async function save(auto) {
  if (!S.project || saving) return saving; const p = S.project;
  saving = (async () => { status(); if (!p.id) { p.id = (await api('new?name=' + encodeURIComponent(p.name), '')).id; }
    const n = E.size, layers = [];
    for (const l of E.layers) { if (l.changed || !l.file) { l.changed = false; const v = Date.now().toString(36), put = async (i) => (await api(`pixels?id=${p.id}&size=${n}&file=layer_${l.id}_${v}${i ? '_f' : ''}`, E.read(l.b, 0, 0, n, n, i), true)).file;
        try { l.file = await put(0); l.finish = l.finished || S.mat ? await put(1) : null; } catch (e) { l.changed = true; throw e; } }
      layers.push({ id: l.id, name: l.name, visible: l.visible, opacity: l.opacity, how: l.how, file: l.file, finish: l.finish }); }
    const c = E.thumb(); await api('thumb?id=' + p.id, await new Promise((r) => c.toBlob(r)), true);
    await api(`save?id=${p.id}${auto ? '&auto=1' : ''}`, { version: 2, name: p.name, model: p.model, size: n, active: E.active?.id, layers }); p.auto = !!auto; })();
  const at = dirtySince; dirtySince = 0; try { await saving; } catch (e) { dirtySince = at || Date.now(); note(t('error') + e.message, 9000); throw e; } finally { saving = null; status(); }
}
setInterval(() => { if (dirtySince && Date.now() - dirtySince > 60000 && !saving && !E.stroke && S.project) save(true).catch(() => {}); }, 5000);
setInterval(() => fetch('/api/hello').catch(() => {}), 25000);
addEventListener('beforeunload', (e) => { if (dirtySince) e.preventDefault(); });

async function newProject(model, name) { await busy(t('loading'), async () => { E.clearAll(); await E.loadModel(model); S.project = { id: null, name, model }; const g = E.addLayer(t('ground')); E.original(g); const l = E.addLayer(`${t('layer')} 1`); E.layers = [g, l]; E.active = l; opened(); }); touched(); }
async function openProject(id, which) { await busy(t('loading'), async () => { const r = await api('project?id=' + encodeURIComponent(id)), j = r[which] || r.project || r.autosave; E.clearAll(); await E.loadModel(j.model);
    const get = async (f) => new Uint8Array(await (await fetch(`/api/pixels?id=${id}&file=${f}`)).arrayBuffer());
    for (const x of j.layers) { const fin = x.finish && await get(x.finish); if (fin && !(j.version > 1)) for (let i = 3; i < fin.length; i += 4) fin[i] = 0; // the first version kept nothing there
      const l = E.addLayer(x.name, { id: x.id, visible: x.visible, opacity: x.opacity, how: x.how, file: x.file, finish: x.finish }); E.setLayer(l, await get(x.file), fin); l.changed = false; E.layers.push(l); }
    E.active = E.layers.find((l) => l.id === j.active) || E.layers.at(-1); S.project = { id, name: j.name, model: j.model, auto: which === 'autosave' }; opened(); }); }
function opened() { $('#name').value = S.project.name; dirtySince = 0; $('#home').close(); view('front'); layers(); swatches(); status(); buttons(); }

// ---------------------------------------------------------------- home
async function home() {
  const d = $('#home'), [models, projects] = await Promise.all([fetch('/api/models').then((r) => r.json()), api('projects')]), card = (src, title, small, f) => el('button', { className: 'card', onclick: f }, el('img', { src, alt: '', onerror() { this.style.visibility = 'hidden'; } }), title, el('small', { textContent: small }));
  d.replaceChildren(el('h1', { textContent: t('homeTitle') }), el('p', { textContent: t('homeText') }));
  if (projects.length) d.append(el('h2', { textContent: t('open') }), el('div', { className: 'cards' }, ...projects.map((p) => el('div', {}, card(`/data/projects/${p.id}/thumb.png?${p.time}`, p.name, [new Date(p.time * 1000).toLocaleString(lang ? 'en' : 'tr', { dateStyle: 'medium', timeStyle: 'short' }), p.game && t('inGame'), p.newer && p.saved && t('recover')].filter(Boolean).join(' · '),
    async () => { if (!await leave()) return; if (p.newer && p.saved) ask(t('recoverAsk'), [[t('useNew'), () => openProject(p.id, 'autosave'), true], [t('useOld'), () => openProject(p.id, 'project')]]); else openProject(p.id, p.saved ? 'project' : 'autosave'); }),
    el('button', { className: 'x', textContent: '✕', title: t('del'), onclick: () => ask(t('removeAsk').replace('%', p.name), [[t('no'), () => {}], [t('yes'), async () => { await api('ungame?id=' + p.id, ''); await api('delete?id=' + p.id, ''); if (S.project?.id === p.id) { S.project.id = null; E.layers.forEach((l) => { l.file = null; }); touched(); } home(); }, true]]) })))));
  d.append(el('h2', { textContent: t('newSuit') }), el('div', { className: 'cards' }, ...models.map((m) => el('div', {}, card(`/data/models/${m.id}/thumb.png?${Date.now()}`, lang ? m.en : m.tr, '', async () => { if (await leave()) newProject(m.id, projects.some((p) => p.name === t('newName')) ? `${t('newName')} ${projects.length + 1}` : t('newName')); })))));
  if (S.project) d.append(el('div', { className: 'row', style: 'margin-top:16px' }, el('button', { textContent: t('close'), onclick: () => d.close() }))); if (!d.open) d.showModal();
}
$('#home').addEventListener('cancel', (e) => { if (!S.project) e.preventDefault(); });
async function leave() { if (!dirtySince || !S.project) return true; try { await save(true); return true; } catch { return false; } }
function ask(text, choices, body) { const d = $('#box'); d.replaceChildren(el('div', { textContent: text }), ...(body ? [body] : []), el('div', { className: 'row', style: 'margin-top:14px' }, ...choices.map(([n, f, main]) => el('button', { textContent: n, className: main ? 'main' : '', onclick: () => { d.close(); f(); } })))); d.showModal(); }

// ---------------------------------------------------------------- panels
function slide(key, value, min, max, set, show = (v) => Math.round(v * 100) + '%', curve = 1) { const k = (v) => ((v - min) / (max - min)) ** (1 / curve) * 1000, out = el('output', { textContent: show(value) }), i = el('input', { type: 'range', min: 0, max: 1000, value: k(value), ariaLabel: t(key), oninput() { const v = min + (this.value / 1000) ** curve * (max - min); out.textContent = show(v); set(v); } }); return el('label', { className: 'slide' }, el('span', { textContent: t(key) }), out, i); }
const check = (key, value, set, tip) => el('label', { className: 'check', title: tip ? t(tip) : '' }, el('input', { type: 'checkbox', checked: value, onchange() { set(this.checked); } }), t(key));
const choose = (key, value, list, set) => el('label', { className: 'pick' }, el('span', { textContent: t(key) }), el('select', { onchange() { set(this.value); this.blur(); } }, ...list.map(([v, n]) => el('option', { value: v, textContent: n, selected: String(v) === String(value) }))));
const cm = (v) => (v * 187.6).toFixed(v < .03 ? 1 : 0) + ' cm';
async function options() {
  const o = $('#options'), k = S.tool, a = [el('h2', { textContent: t(k) })];
  if (['brush', 'erase', 'line', 'curve'].includes(k)) a.push(slide('size', S.r, .0012, .2, (v) => { S.r = v; hoverRing(); }, cm, 2.2), slide('hard', S.hard, 0, 1, (v) => { S.hard = v; }));
  if (k === 'fill') { a.push(choose('what', S.what, [['part', t('whatPart')], ['colour', t('whatColour')], ['section', t('whatSection')], ['all', t('whatAll')]], (v) => { S.what = v; options(); })); if (S.what === 'colour') a.push(slide('tolerance', S.tolerance, .01, .6, (v) => { S.tolerance = v; })); }
  if (k === 'emblem') { const list = await api('emblems'); if (S.tool !== 'emblem') return; if (!S.emblem) await setEmblem(list[0]);
    a.push(el('div', { className: 'emblems' }, ...list.map((u) => el('button', { className: S.emblem?.url === u ? 'on' : '', onclick: async () => { await setEmblem(u); options(); } }, el('img', { src: u, alt: u.split('/').pop() }))), el('button', { className: 'add', textContent: '+', title: t('addImage'), onclick: () => file((f) => busy(t('loading'), async () => { const r = await api('emblem?name=' + encodeURIComponent(f.name), f, true); S.tint = false; await setEmblem(r.url); options(); })) })),
      slide('size', S.eSize, .02, .9, (v) => { S.eSize = v; }, cm, 1.6), slide('angle', S.angle, -180, 180, (v) => { S.angle = v; }, (v) => Math.round(v) + '°'), check('tint', S.tint, (v) => { S.tint = v; }), check('centre', S.centre, (v) => { S.centre = v; }), E.mirror ? check('flip', S.flip, (v) => { S.flip = v; }) : ''); }
  if (!['pick', 'turn'].includes(k)) a.push(slide('opacity', S.opacity, .02, 1, (v) => { S.opacity = v; }), check('mirror', E.mirror, (v) => { E.mirror = v; E.dirty = true; if (k === 'emblem') options(); }));
  if (['brush', 'erase', 'line', 'curve'].includes(k)) a.push(check('limit', S.limit, (v) => { S.limit = v; })); if (k === 'pick' || k === 'turn') a.push(el('p', { textContent: t(k + 'Hint') }));
  o.replaceChildren(...a); $('#hint').textContent = t(k + 'Hint');
}
async function setEmblem(url) { const im = new Image(); im.src = url; await im.decode(); const k = 1024 / Math.max(im.naturalWidth || 1024, im.naturalHeight || 1024), w = Math.round((im.naturalWidth || 1024) * k), h = Math.round((im.naturalHeight || 1024) * k), c = el('canvas', { width: w, height: h }); c.getContext('2d').drawImage(im, 0, 0, w, h);
  const gl = E.gl; if (S.emblem) gl.deleteTexture(S.emblem.tex); const tex = E.tex(w, h, gl.RGBA8, null, true); gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, true); gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, gl.RGBA, gl.UNSIGNED_BYTE, c); gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, false); gl.generateMipmap(gl.TEXTURE_2D); S.emblem = { url, tex, ratio: h / w }; }
let fileThen; function file(f) { fileThen = f; $('#file').value = ''; $('#file').click(); } $('#file').onchange = () => { const f = $('#file').files[0]; if (f) fileThen(f); };

function tools() { $('#tools').replaceChildren(...TOOLS.map(([k, key, icon]) => { const b = el('button', { title: `${t(k)} (${key})`, className: S.tool === k ? 'on' : '', onclick: () => setTool(k) }); b.innerHTML = `<svg viewBox="0 0 24 24">${icon}</svg>`; b.append(t(k)); return b; })); }
function setTool(k) { if (E.stroke) { E.cancel(); act = null; } S.tool = k; ring = null; E.dirty = true; tools(); options(); }
function setMat(m, keepColour) { S.chosen = m; const { c1, c2, pat } = S.mat; S.mat = { ...m }; if (keepColour) Object.assign(S.mat, { c1, c2 }); else if (m.takes && pat !== 13) S.mat.c1 = c1; delete S.mat.takes; if (['pick', 'turn', 'erase'].includes(S.tool)) setTool('brush'); matUi(); }
function matUi() { const m = S.mat; $('#c1').value = m.c1; $('#c2').value = m.c2; document.querySelectorAll('.mats button').forEach((b) => b.classList.toggle('on', b.mat === S.chosen)); const pattern = m.pat > 0 && m.pat < 12, lines = pattern && ![1, 6, 7, 8].includes(m.pat), set = (k) => (v) => { m[k] = v; };
  $('#shade').replaceChildren(...['ink', 'soft', 'own'].map((v) => el('button', { textContent: t('shade' + v[0].toUpperCase() + v.slice(1)), title: t('shade' + v[0].toUpperCase() + v.slice(1) + 'Tip'), className: m.shade === v ? 'on' : '', disabled: m.pat === 13, onclick: () => { m.shade = v; matUi(); } })));
  $('#matSet').replaceChildren(el('h2', { textContent: t('matSet') }), ...(pattern ? [slide('scale', m.scale, 4, 90, set('scale'), (v) => Math.round(v), 1.6), slide('rot', m.rot, -90, 90, set('rot'), (v) => Math.round(v) + '°'), slide('strength', m.strength, 0, 1, set('strength'))] : m.pat === 12 ? [slide('strength', m.strength, 0, 1, set('strength'))] : []),
    ...(lines ? [slide('width', m.width, .02, .6, set('width')), check('linesOnly', m.lines, set('lines'))] : []), ...(pattern ? [choose('proj', m.proj, [[0, t('projWrap')], [1, t('projFront')], [2, t('projAll')]], (v) => { m.proj = +v; })] : []), ...(m.pat === 13 ? [] : [slide('shine', m.shine, 0, 1, set('shine')), slide('glow', m.glow, 0, 1, set('glow'))])); }
function swatches() { for (const [id, list] of [['#matGame', GAME], ['#matOwn', OWN]]) $(id).replaceChildren(...list.map((m) => { const b = el('button', { onclick: () => setMat(m), title: m.name[lang] }, el('img', { src: E.swatch(m.pat === 13 ? { ...m, pat: 0, c1: '#9aa3b2' } : m).toDataURL(), alt: '' }), m.name[lang]); b.mat = m; return b; })); matUi(); }
function palette() { store('colours', S.colours); $('#palette').replaceChildren(...S.colours.map((c, i) => el('button', { style: `background:${c}`, title: c, onclick: () => colour(c), oncontextmenu(e) { e.preventDefault(); S.colours.splice(i, 1); palette(); } })), el('button', { className: 'add', textContent: '+', title: t('addColour'), onclick: () => { if (!S.colours.includes(S.mat.c1)) S.colours.push(S.mat.c1); palette(); } })); }
function colour(c) { S.mat.c1 = c; if (S.mat.pat === 13) S.mat.pat = 0; matUi(); }
$('#c1').oninput = (e) => { S.mat.c1 = e.target.value; if (S.mat.pat === 13) setMat(OWN[0], true); }; $('#c2').oninput = (e) => { S.mat.c2 = e.target.value; }; $('#swap').onclick = () => { [S.mat.c1, S.mat.c2] = [S.mat.c2, S.mat.c1]; matUi(); };

// layers: the uppermost first
function layers() {
  const L = $('#layers'); L.replaceChildren(...[...E.layers].reverse().map((l) => { const name = el('span', { className: 'name', textContent: l.name }); name.ondblclick = () => { const i = el('input', { value: l.name, maxLength: 40, onblur() { l.name = this.value.trim() || l.name; touched(); layers(); }, onkeydown(e) { e.stopPropagation(); if (e.key === 'Enter') this.blur(); } }); name.replaceChildren(i); i.select(); };
    return el('div', { className: 'layer' + (l === E.active ? ' on' : '') + (l.visible ? '' : ' off'), onclick: () => { E.active = l; layers(); } }, el('button', { textContent: l.visible ? '👁' : '–', onclick(e) { e.stopPropagation(); l.visible = !l.visible; E.changed(); touched(); layers(); } }), name); }));
  const a = E.active, i = E.layers.indexOf(a), order = (list, act) => { const was = [...E.layers], wa = E.active, go = (x, y) => { E.layers = [...x]; E.active = y; E.changed(); touched(); layers(); }; go(list, act); E.remember({ undo: () => go(was, wa), redo: () => go(list, act) }); };
  const move = (d) => { const q = [...E.layers]; [q[i], q[i + d]] = [q[i + d], q[i]]; order(q, a); }, insert = (l) => { const q = [...E.layers]; q.splice(i + 1, 0, l); order(q, l); };
  const clone = (l, o = {}) => { const c = E.addLayer(l.name, { visible: l.visible, opacity: l.opacity, how: l.how, ...o }), n = E.size; E.setLayer(c, E.read(l.b, 0, 0, n, n, 0), E.read(l.b, 0, 0, n, n, 1)); return c; };
  $('#layerButtons').replaceChildren(...[['newLayer', () => { let k = E.layers.length; while (E.layers.some((l) => l.name === `${t('layer')} ${k}`)) k++; insert(E.addLayer(`${t('layer')} ${k}`)); }, true], ['copy', () => insert(clone(a)), true], ['up', () => move(1), i < E.layers.length - 1], ['down', () => move(-1), i > 0],
    ['mergeDown', () => { const b = E.layers[i - 1], c = clone(b, { opacity: 1, how: 0 }), q = E.layers.filter((l) => l !== a); merge(a, c); q[i - 1] = c; order(q, c); }, i > 0 && a.how === 0 && E.layers[i - 1]?.opacity === 1 && a.visible && E.layers[i - 1]?.visible], ['del', () => order(E.layers.filter((l) => l !== a), E.layers[i - 1] || E.layers[1]), E.layers.length > 1]].map(([k, f, ok]) => el('button', { textContent: t(k), onclick: f, disabled: !ok })));
  $('#layerSet').replaceChildren(slide('opacity', a.opacity, 0, 1, (v) => { a.opacity = v; E.changed(); touched(); }), choose('how', a.how, T.hows[lang].map((n, k) => [k, n]), (v) => { a.how = +v; E.changed(); touched(); layers(); }));
  $('#honest').replaceChildren(el('h2', { textContent: t('honestTitle') }), el('p', { textContent: t('honest') }));
}
function merge(top, bottom) { const n = E.size, A = [E.read(top.b, 0, 0, n, n, 0), E.read(top.b, 0, 0, n, n, 1)], B = [E.read(bottom.b, 0, 0, n, n, 0), E.read(bottom.b, 0, 0, n, n, 1)];
  for (let i = 0; i < A[0].length; i += 4) { const a = A[0][i + 3] / 255 * top.opacity; if (!a) continue; const b = B[0][i + 3] / 255 * (1 - a), o = a + b; for (const k of [0, 1]) for (let c = 0; c < 3 + k; c++) B[k][i + c] = Math.round((A[k][i + c] * a + B[k][i + c] * b) / o); B[0][i + 3] = Math.round(o * 255); } E.setLayer(bottom, ...B); }

// ---------------------------------------------------------------- the camera
const VIEWS = { front: [0, .02, 3.8, [0, -.13, 0]], back: [Math.PI, .02, 3.8, [0, -.13, 0]], left: [Math.PI / 2, .02, 3.8, [0, -.13, 0]], right: [-Math.PI / 2, .02, 3.8, [0, -.13, 0]], face: [0, 0, .85, [0, .64, 0]], chest: [0, 0, 1.25, [0, .3, 0]] };
function view(k) { const [yaw, pitch, d, at] = VIEWS[k]; Object.assign(E.cam, { yaw, pitch, dist: d, at: [...at] }); E.flat = { zoom: 1, x: 0, y: 0 }; E.moved(); }
function views() { $('#views').replaceChildren(...['front', 'back', 'left', 'right', 'face', 'chest'].map((k, i) => el('button', { textContent: t('v' + k[0].toUpperCase() + k.slice(1)), title: String(i + 1), onclick: () => view(k) })), el('button', { textContent: t('vStand'), className: E.pose ? 'on' : '', onclick() { E.setPose(E.pose ? 0 : 1); views(); } })); }
function turnBy(dx, dy) { E.cam.yaw -= dx * .008; E.cam.pitch = Math.max(-1.5, Math.min(1.5, E.cam.pitch + dy * .008)); E.moved(); }
function moveBy(dx, dy, flat) { const r = devicePixelRatio; if (flat) { const f = E.flatBox(); E.flat.x += dx * r / f.s; E.flat.y += dy * r / f.s; E.dirty = true; return; } const m = E.matrices(1, 1), k = 2 * Math.tan(E.cam.fov / 2) * E.cam.dist / canvas.clientHeight; E.cam.at = E.cam.at.map((v, i) => Math.max(-1.6, Math.min(1.6, v - m.right[i] * dx * k + m.up[i] * dy * k))); E.moved(); }

// ---------------------------------------------------------------- the pointer
let act = null;
const at = (e) => { const b = canvas.getBoundingClientRect(), k = canvas.width / b.width; return [(e.clientX - b.left) * k, (e.clientY - b.top) * k]; };
const radius = (e) => S.r * (e?.pointerType === 'pen' ? Math.max(.08, e.pressure) : 1);
function hoverRing() { const r = ['brush', 'erase', 'line', 'curve'].includes(S.tool) && hover ? [...hover.p, S.r] : null; if (r || ring) { ring = r; E.dirty = true; } }
// a line on the canvas as pieces on the body: broken where the surface jumps (from an arm to the body behind it)
function path(pts, r0, r1 = r0) { const out = []; let was = null; const step = 2.5; for (let i = 0; i + 1 < pts.length || i === 0; i++) { const a = pts[i], b = pts[i + 1] || a, n = Math.max(1, Math.ceil(Math.hypot(b[0] - a[0], b[1] - a[1]) / step));
    for (let k = i ? 1 : 0; k <= n; k++) { const q = E.pick(a[0] + (b[0] - a[0]) * k / n, a[1] + (b[1] - a[1]) * k / n), r = r0 + (r1 - r0) * k / n; if (!q) { was = null; continue; } const c = was && dist(was.p, q.p) < Math.max(.05, S.r) ? was : q; out.push([[...c.p, r], [...q.p, r], q.n]); was = q; } } return out; }
const stroke = (mode, what, o = {}) => { if (!E.active) return false; if (!E.active.visible) { note(t('hidden')); return false; } E.begin({ material: { ...S.mat }, opacity: S.opacity, mode, what, ...o }); return true; };
function done() { if (E.commit()) touched(); buttons(); }
function limit(h) { if (S.limit && h && E.stroke) E.stroke.limit = h.region; }

function stampAt(x, y, h) { // the emblem's frame: up is what is up on the screen
  if (!S.emblem) return null; let up = null; for (const d of [14, 7, 3]) { const q = E.pick(x, y - d), w = E.pick(x, y + d); const a = q && dist(q.p, h.p) < .2 ? sub(q.p, h.p) : w && dist(w.p, h.p) < .2 ? sub(h.p, w.p) : null; if (a && Math.hypot(...a) > 1e-5) { up = a; break; } } up = up || [0, 1, 0];
  let c = h.p, n = h.n, single = false; const arm = h.region >= 4 && h.region < 10, near = Math.abs(c[0]) < S.eSize * .22 && (h.region < 4); if (S.centre && near) { c = [0, c[1], c[2]]; n = norm([0, n[1], n[2]]); up = [0, 1, 0]; single = true; } if (!arm && !h.flat) n = norm(n.map((v, i) => v * .5 + E.nearNormal(h)[i] * .5)); if (single) n = norm([0, n[1], n[2]]);
  let b = norm(sub(up, n.map((v) => v * dot(up, n)))), a = cross(b, n); const g = S.angle * Math.PI / 180, cs = Math.cos(g), sn = Math.sin(g); const T1 = a.map((v, i) => v * cs - b[i] * sn), B1 = a.map((v, i) => v * sn + b[i] * cs), k = S.eSize / Math.max(1, S.emblem.ratio); return { c, n, t: T1, b: B1, size: [k, k * S.emblem.ratio], tex: S.emblem.tex, tint: S.tint, flip: S.flip, single }; }
E.nearNormal = (h) => { const s = [0, 0, 0], P = E.places(), n = E.size; for (let y = -48; y <= 48; y += 16) for (let x = -48; x <= 48; x += 16) { const X = h.x + x, Y = h.y + y, i = (Y * n + X) * 4; if (X < 0 || Y < 0 || X >= n || Y >= n || P[i + 3] <= 0 || dist([P[i], P[i + 1], P[i + 2]], h.p) > .12) continue; E.normal(X, Y).forEach((v, k) => { s[k] += v; }); } return norm(s); };

canvas.addEventListener('contextmenu', (e) => e.preventDefault());
canvas.addEventListener('pointerdown', (e) => { if (!S.project) return; canvas.setPointerCapture(e.pointerId); $('#menu').hidden = true; document.activeElement?.blur?.(); const [x, y] = at(e), flat = x >= E.areas().solid.w, k = S.tool;
  if (act?.kind === 'bend') { if (e.button === 0) { act = null; done(); } return; } if (act) return;
  if (e.button === 2 || e.button === 1 || k === 'turn') { act = { kind: e.button === 1 || e.shiftKey || flat ? 'move' : 'turn', x: e.clientX, y: e.clientY, flat }; return; }
  if (e.button !== 0) return; const h = E.pick(x, y); if (e.altKey || k === 'pick') { if (h) colour(E.colour(h.x, h.y)); return; }
  if (!h && k !== 'line' && k !== 'curve') { act = { kind: flat ? 'move' : 'turn', x: e.clientX, y: e.clientY, flat }; return; }      // beside the model: turn it
  if (k === 'brush' || k === 'erase') { if (!stroke(k === 'erase' ? 1 : 0, k)) return; limit(h); const from = e.shiftKey && last && last.flat === flat ? [last.at, [x, y]] : [[x, y]]; act = { kind: 'paint', at: [x, y], r: radius(e), flat }; E.dabs(path(from, radius(e)), S.hard); return; }
  if (k === 'line' || k === 'curve') { if (!stroke(0, k)) return; limit(h); act = { kind: 'line', a: [x, y], b: [x, y], curve: k === 'curve' }; return; }
  if (k === 'fill') { if (!stroke(0, k)) return; if (S.what === 'colour') { E.stroke.mode = 3; const s = E.stroke; E.stroke = null; E.stale = true; E.flood(h.x, h.y, S.tolerance); s.mode = 0; E.stroke = s; } else E.fill({ part: 1, section: 2, all: 0 }[S.what], S.what === 'part' ? h.region : h.section); done(); return; }
  if (k === 'emblem') { if (!S.emblem) return note(t('noEmblem')); if (stroke(2, k, { stamp: stampAt(x, y, h) })) { E.stroke.material.shine = S.mat.shine; E.changed(); act = { kind: 'stamp' }; } } });
canvas.addEventListener('pointermove', (e) => { const [x, y] = at(e);
  if (!act) { hover = S.project && !e.buttons ? E.pick(x, y) : null; hoverRing(); return; }
  if (act.kind === 'turn') turnBy(e.clientX - act.x, e.clientY - act.y); if (act.kind === 'move') moveBy(e.clientX - act.x, e.clientY - act.y, act.flat); act.x = e.clientX; act.y = e.clientY;
  if (act.kind === 'paint') { const list = (e.getCoalescedEvents?.() || []).map(at); if (!list.length) list.push([x, y]); const r = radius(e); E.dabs(path([act.at, ...list], act.r, r), S.hard); act.at = list.at(-1); act.r = r; hover = E.pick(x, y); hoverRing(); }
  if (act.kind === 'line') { act.b = [x, y]; E.wipe(); E.dabs(path([act.a, act.b], S.r), S.hard); }
  if (act.kind === 'bend') bend(x, y); if (act.kind === 'stamp') { const h = E.pick(x, y); if (h) { E.stroke.stamp = stampAt(x, y, h); E.changed(); } } });
function bend(x, y) { const { a, b } = act, c = [2 * x - (a[0] + b[0]) / 2, 2 * y - (a[1] + b[1]) / 2], pts = []; for (let i = 0; i <= 40; i++) { const u = i / 40, v = 1 - u; pts.push([v * v * a[0] + 2 * u * v * c[0] + u * u * b[0], v * v * a[1] + 2 * u * v * c[1] + u * u * b[1]]); } E.wipe(); E.dabs(path(pts, S.r), S.hard); }
const up = (e) => { if (!act) return; const k = act.kind; if (k === 'paint') { last = { at: act.at, flat: act.flat }; act = null; done(); } else if (k === 'line') { if (act.curve && Math.hypot(act.a[0] - act.b[0], act.a[1] - act.b[1]) > 6) act.kind = 'bend'; else { if (act.a === act.b || !act.curve) { act = null; done(); } else { act = null; E.cancel(); } } } else if (k === 'stamp') { act = null; done(); } else if (k !== 'bend') act = null; };
canvas.addEventListener('pointerup', up); canvas.addEventListener('pointercancel', () => { if (E.stroke) E.cancel(); act = null; }); canvas.addEventListener('pointerleave', () => { hover = null; hoverRing(); });
canvas.addEventListener('wheel', (e) => { e.preventDefault(); const d = -Math.sign(e.deltaY || e.deltaX), [x] = at(e), [px, py] = at(e); if (e.ctrlKey) { if (S.tool === 'emblem') S.eSize = Math.max(.02, Math.min(.9, S.eSize * (d > 0 ? 1.08 : .926))); else S.r = Math.max(.0012, Math.min(.2, S.r * (d > 0 ? 1.12 : .893))); options(); hoverRing(); return; } if (e.shiftKey && S.tool === 'emblem') { S.angle = ((S.angle + d * 5 + 540) % 360) - 180; options(); return; }
  if (x >= E.areas().solid.w) { const f = E.flatBox(), { flat } = E.areas(), k = Math.max(.5, Math.min(24, E.flat.zoom * (d > 0 ? 1.2 : 1 / 1.2))), u = (px - flat.x - f.x) / f.s, v = (py - f.y) / f.s; E.flat.zoom = k; const s = E.flatBox().s; E.flat.x = (px - flat.x - u * s - (flat.w - s) / 2) / s; E.flat.y = (py - v * s - (flat.h - s) / 2) / s; E.dirty = true; return; }
  const h = E.pick(...at(e)), was = E.cam.dist; E.cam.dist = Math.max(.25, Math.min(7, was * (d > 0 ? .88 : 1.136))); // towards what is under the pointer
  const m = E.matrices(1, 1), k = 2 * Math.tan(E.cam.fov / 2) * (was - E.cam.dist) / canvas.height, dx = (x - E.areas().solid.w / 2) * k, dy = (py - canvas.height / 2) * k; if (h) E.cam.at = E.cam.at.map((v, i) => v + m.right[i] * dx - m.up[i] * dy); E.moved(); }, { passive: false });
$('#split').addEventListener('pointerdown', (e) => { e.target.setPointerCapture(e.pointerId); e.target.onpointermove = (q) => { E.split = Math.max(.2, Math.min(.85, (q.clientX - canvas.getBoundingClientRect().left) / canvas.clientWidth)); place(); E.moved(); }; e.target.onpointerup = () => { e.target.onpointermove = null; }; });
function place() { $('#split').hidden = E.mode !== 'both'; $('#split').style.left = E.split * 100 + '%'; }

// ---------------------------------------------------------------- buttons and keys
function buttons() { $('#bUndo').disabled = !E.undos.length; $('#bRedo').disabled = !E.redos.length; document.querySelectorAll('[data-look]').forEach((b) => b.classList.toggle('on', +b.dataset.look === E.look)); document.querySelectorAll('[data-mode]').forEach((b) => b.classList.toggle('on', b.dataset.mode === E.mode)); }
E.onchange = buttons; const undo = (k) => { if (E.stroke) { E.cancel(); act = null; return; } if (E[k]()) { touched(); layers(); } buttons(); };
$('#bUndo').onclick = () => undo('undo'); $('#bRedo').onclick = () => undo('redo'); $('#bSave').onclick = () => save().then(() => note(t('savedNow'))).catch(() => {}); $('#bHome').onclick = () => home();
$('#name').onchange = (e) => { S.project.name = e.target.value.trim() || S.project.name; e.target.value = S.project.name; touched(); }; $('#name').onkeydown = (e) => { e.stopPropagation(); if (e.key === 'Enter') e.target.blur(); };
document.querySelectorAll('[data-look]').forEach((b) => { b.onclick = () => { E.look = +b.dataset.look; E.dirty = true; buttons(); }; }); document.querySelectorAll('[data-mode]').forEach((b) => { b.onclick = () => { E.mode = b.dataset.mode; place(); E.moved(); buttons(); }; });
$('#bGame').onclick = () => busy(t('sending'), async () => { await save(); const p = S.project; const r = await api(`export?id=${p.id}&name=${encodeURIComponent(p.name)}&model=${p.model}&size=${E.size}`, E.exportPixels(), true); note(t(r.ready ? 'sent' : 'sentOld'), 14000); });
const down = (blob, name) => { const a = el('a', { href: URL.createObjectURL(blob), download: name }); a.click(); setTimeout(() => URL.revokeObjectURL(a.href), 5000); };
$('#bMore').onclick = (e) => { const m = $('#menu'), b = e.target.getBoundingClientRect(); m.hidden = !m.hidden; m.style.top = b.bottom + 6 + 'px'; m.style.right = innerWidth - b.right + 'px'; const item = (k, f) => el('button', { textContent: t(k), onclick: () => { m.hidden = true; f(); } });
  m.replaceChildren(item('mPng', () => { E.composite(true); const n = E.size, c = el('canvas', { width: n, height: n }); c.getContext('2d').putImageData(new ImageData(new Uint8ClampedArray(E.read(E.comp[0].b, 0, 0, n, n)), n, n), 0, 0); c.toBlob((x) => down(x, S.project.name + '.png')); }),
    item('mImport', () => file((f) => busy(t('loading'), async () => { const b = await createImageBitmap(f), n = E.size; if (b.width !== b.height) throw new Error(t('badSize')); const c = el('canvas', { width: n, height: n }), g = c.getContext('2d'); g.drawImage(b, 0, 0, n, n); const l = E.addLayer(f.name.replace(/\.\w+$/, '')), was = [...E.layers], wa = E.active, now = [...was, l]; E.setLayer(l, new Uint8Array(g.getImageData(0, 0, n, n).data.buffer)); const go = (x, y) => { E.layers = [...x]; E.active = y; E.changed(); touched(); layers(); }; go(now, l); E.remember({ undo: () => go(was, wa), redo: () => go(now, l) }); }))),
    item('mShot', () => E.thumb(900, 1200).toBlob((x) => down(x, S.project.name + '_model.png'))), item('mUngame', async () => { if (S.project.id) await api('ungame?id=' + S.project.id, ''); note(t('removed')); }), item('mKeys', () => ask(t('mKeys'), [[t('close'), () => {}]], el('table', {}, ...T.keys[lang].map(([k, v]) => el('tr', {}, el('td', {}, el('kbd', { textContent: k })), el('td', { textContent: v })))))), item('mLang', () => { lang = 1 - lang; store('lang', lang); words(); })); };
addEventListener('pointerdown', (e) => { if (!e.target.closest('#menu, #bMore')) $('#menu').hidden = true; });
addEventListener('keydown', (e) => { if (e.target.matches('input:not([type=range]):not([type=checkbox]), select') || document.querySelector('dialog[open]')) return; const k = e.key.toLowerCase();
  if (e.ctrlKey) { if (k === 'z') { e.preventDefault(); undo(e.shiftKey ? 'redo' : 'undo'); } else if (k === 'y') { e.preventDefault(); undo('redo'); } else if (k === 's') { e.preventDefault(); $('#bSave').click(); } return; }
  const tool = TOOLS.find((x) => x[1].toLowerCase() === k); if (tool) setTool(tool[0]); else if (k === 'escape') { if (E.stroke) E.cancel(); act = null; } else if (k === 'm') { E.mirror = !E.mirror; E.dirty = true; options(); } else if (k === 'x') $('#swap').click();
  else if (e.key === '[' || e.key === ']' || k === 'ğ' || k === 'ü') { S.r = Math.max(.0012, Math.min(.2, S.r * (e.key === ']' || k === 'ü' ? 1.15 : .87))); options(); hoverRing(); } else if (k >= '1' && k <= '6') view(Object.keys(VIEWS)[k - 1]); });

function words() { document.documentElement.lang = lang ? 'en' : 'tr'; document.title = t('title'); document.querySelectorAll('[data-t]').forEach((e) => { e.textContent = t(e.dataset.t); }); document.querySelectorAll('[data-tip]').forEach((e) => { e.title = t(e.dataset.tip); }); tools(); options(); palette(); views(); if (S.project) { layers(); swatches(); status(); } if ($('#home').open) home(); }
function fit() { const k = devicePixelRatio, w = Math.round(canvas.clientWidth * k), h = Math.round(canvas.clientHeight * k); if (w && h && (canvas.width !== w || canvas.height !== h)) { canvas.width = w; canvas.height = h; E.moved(); } }
new ResizeObserver(fit).observe($('#stage')); (function frame() { requestAnimationFrame(frame); fit(); if (E.dirty) E.draw(ring); })();
canvas.addEventListener('webglcontextlost', () => note(t('error') + 'WebGL', 1e6));
window.painter = { E, S, home, save, newProject, openProject, thumbs: async () => { for (const m of await (await fetch('/api/models')).json()) { E.clearAll(); await E.loadModel(m.id); const g = E.addLayer('x'); E.original(g); E.layers = [g]; await api('modelthumb?id=' + m.id, await new Promise((r) => E.thumb().toBlob(r)), true); } } };
words(); (async () => { const m = await (await fetch("/api/models")).json(); if (!(await fetch(`/data/models/${m.at(-1).id}/thumb.png`)).ok) await busy(t("loading"), painter.thumbs); home(); })();
