'use strict';
/* Evo Live Map web UI.
   Talks to livemap-core (the C++ engine) through the Tauri shell:
   invoke('core_send') sends a command; 'core' events carry the core's JSON lines. */

const TAURI = window.__TAURI__;
const invoke = TAURI.core.invoke;
const listen = TAURI.event.listen;
const emitEv = TAURI.event.emit;
const POPOUT = typeof window.__MAP_INDEX__ === 'number';

const $ = (s, r = document) => r.querySelector(s);
const $$ = (s, r = document) => Array.from(r.querySelectorAll(s));
const esc = s => String(s ?? '').replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const store = {
  get(k, d) { try { const v = localStorage.getItem('elm.' + k); return v === null ? d : JSON.parse(v); } catch (e) { return d; } },
  set(k, v) { try { localStorage.setItem('elm.' + k, JSON.stringify(v)); } catch (e) { /* storage unavailable */ } }
};

const WB_PRESETS = {
  aem1: { label: 'AEM 30-2300 gen 1 (0–5 V = 10–20 AFR)', a0: 10, a5: 20 },
  aemx: { label: 'AEM X-Series 30-0300 (0–5 V = 8.5–18 AFR)', a0: 8.5, a5: 18 },
  inno: { label: 'Innovate LC-1 / LC-2 default (0–5 V = 7.35–22.39 AFR)', a0: 7.35, a5: 22.39 },
  custom: { label: 'Custom (PLX or a reprogrammed controller)' }
};
const LAYOUTS = [['auto', 'Auto', 'Fit all ticked maps'], ['1', '1', 'Single map'], ['2h', '1|1', 'Two side by side'], ['2v', '1/1', 'Two stacked'], ['4', '2×2', 'Four-way split']];
const TABS = [['connect', 'Connect & Setup'], ['live', 'Live Map'], ['logger', 'Logger'], ['patcher', 'Patcher'], ['about', 'About']];

const S = {
  tab: store.get('tab', 'connect'),
  coreAlive: false, version: '',
  devices: [], deviceId: store.get('deviceId', ''), deviceIndex: -1,
  models: [], modelId: store.get('modelId', 0),
  protos: [], protoId: store.get('protoId', null),
  kbaud: store.get('kbaud', 0),   // K-line speed: 0 = auto (15625, then 62500)
  connected: false, connecting: false, failed: false, romId: '',
  maps: [], mut: {}, live: [],
  open: store.get('openMaps', []),
  popped: new Set(),
  layout: store.get('layout', 'auto'),
  edited: {},
  sel: null,                 // cursor cell { map, row, col }
  anchor: null,              // corner a Shift-selection grows from
  selKeys: new Set(),        // every selected cell (row * cols + col) of the cursor's map
  pend: {},                  // map index -> Map(cell key -> { v: last value sent, n: replies still due })
  steps: store.get('steps', {}),   // map name -> { v, mode: 'abs' | 'pct' }
  editing: false,
  logs: [], showTech: store.get('showTech', false),
  wb: Object.assign({ source: 'ecu', preset: 'aem1', a0: 10, a5: 20, port: '', proto: 'aem' }, store.get('wb', {})),
  wbv: { state: 'stopped', text: '', afr: null, lambda: null, status: -1, statusText: '', fresh: false },
  wbPorts: [], wbOp20: false, whist: [],
  resetArmed: false,
  logger: { recording: false, path: '', rows: 0, seconds: 0 },
  chartSel: store.get('chartSel', []),
  hist: [],
  // EvoScan channels (Logger)
  lc: { found: [], files: [], items: [], skipped: [], mutTable: '', direct: false },
  lcSeen: false, lcSelSent: false, lmon: null, lcFilter: '',
  logFiles: store.get('logFiles', null), logSel: store.get('logSel', null),
  charts: store.get('charts', []),
  lv: {}, lhz: 0, ehist: [],
  patcher: { xml: '', rom: '', romSize: 0, dirty: false, patches: [] },
  patchSel: null, forceArm: null, overwriteArm: false,
};

const LOGO = '<svg width="28" height="28" viewBox="0 0 64 64" aria-hidden="true"><rect x="4" y="4" width="56" height="56" rx="14" fill="#1C222B" stroke="#F5A524" stroke-width="3"/><g fill="#F5A524" opacity="0.35"><rect x="14" y="36" width="8" height="8" rx="1.5"/><rect x="24" y="36" width="8" height="8" rx="1.5"/><rect x="34" y="26" width="8" height="8" rx="1.5"/><rect x="24" y="26" width="8" height="8" rx="1.5"/></g><path d="M12 46 L24 38 L34 30 L52 16" fill="none" stroke="#F5A524" stroke-width="4" stroke-linecap="round" stroke-linejoin="round"/><circle cx="34" cy="30" r="5" fill="#4FD1C5"/></svg>';
const I_POP = '<svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" aria-hidden="true"><path d="M14 4h6v6M20 4l-9 9M18 14v6H4V6h6"/></svg>';
const I_X = '<svg width="12" height="12" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.5" aria-hidden="true"><path d="M6 6l12 12M18 6L6 18"/></svg>';

// ------------------------------------------------------------------ helpers

function send(obj) {
  invoke('core_send', { line: JSON.stringify(obj) }).catch(err => addLog('warn', 'Could not reach livemap-core: ' + err));
}
function decimals(f) { const m = /%[-+ #0]*\d*\.(\d+)[fg]/.exec(f || ''); return m ? +m[1] : 0; }
function fmt(v, f) { return Number(v).toFixed(decimals(f)); }
function fmtLive(v) { const a = Math.abs(v); return Number(v).toFixed(a >= 100 ? 0 : a >= 10 ? 1 : 2); }
function nearest(arr, v) { let b = 0, bd = Infinity; for (let i = 0; i < arr.length; i++) { const d = Math.abs(arr[i] - v); if (d < bd) { bd = d; b = i; } } return b; }
function prep(m) { let lo = Infinity, hi = -Infinity; for (const v of m.cells) { if (v < lo) lo = v; if (v > hi) hi = v; } m._lo = lo; m._hi = hi; m._lr = -1; m._lc = -1; }
function cellBg(m, v) { const t = m._hi > m._lo ? Math.max(0, Math.min(1, (v - m._lo) / (m._hi - m._lo))) : 0.5; return 'hsl(' + Math.round(210 - t * 195) + ',55%,30%)'; }
function editedSet(i) { return S.edited[i] || (S.edited[i] = new Set()); }
function opt(v, label, sel) { return '<option value="' + esc(v) + '"' + (sel ? ' selected' : '') + '>' + esc(label) + '</option>'; }
function shortName(n) { n = String(n || ''); return n.length > 9 ? n.slice(0, 9) : n; }

// ------------------------------------------------------------------ log

function logLine(e) {
  const cls = e.level === 'debug' ? 'debug' : e.level === 'warn' ? 'warn' : (/^(Connected|ECU answered|ECU identified)/.test(e.text) ? 'good' : '');
  return '<div class="' + cls + '"><span class="t">' + e.t + '</span>' + (e.level === 'warn' && !/^WARNING/.test(e.text) ? 'WARNING: ' : '') + esc(e.text) + '</div>';
}
function addLog(level, text) {
  const e = { t: new Date().toTimeString().slice(0, 8), level, text: String(text) };
  S.logs.push(e);
  if (S.logs.length > 3000) S.logs.splice(0, S.logs.length - 3000);
  const el = $('#log');
  if (el && (level !== 'debug' || S.showTech)) {
    const atBottom = el.scrollHeight - el.scrollTop - el.clientHeight < 40;
    el.insertAdjacentHTML('beforeend', logLine(e));
    if (atBottom) el.scrollTop = el.scrollHeight;
  }
}
function renderLog() {
  const el = $('#log'); if (!el) return;
  el.innerHTML = S.logs.filter(e => e.level !== 'debug' || S.showTech).slice(-800).map(logLine).join('');
  el.scrollTop = el.scrollHeight;
}

// ------------------------------------------------------------------ app bar & tabs

function currentDevice() { return S.devices[S.deviceIndex]; }
function statusInfo() {
  if (!S.coreAlive) return ['', 'Starting the engine…'];
  if (S.connecting) return ['busy', 'Connecting…'];
  if (S.connected) return ['on', 'Connected · ' + (currentDevice() ? currentDevice().label : 'adapter') + ' · ROM ' + (S.romId || '?')];
  if (S.failed) return ['err', 'Connection failed · see the log'];
  if (!S.devices.length) return ['', 'No adapter found · plug in the cable'];
  return ['', 'Not connected · adapter ready'];
}
function canConnect() { return S.connected || (S.coreAlive && !S.connecting && S.deviceIndex >= 0 && S.protoId !== null); }
function connectLabel() { return S.connected ? 'Disconnect ECU' : (S.connecting ? 'Connecting…' : 'Connect ECU'); }
function wbIndex() {
  if (S.wb.source !== 'ecu') return -1;
  for (const [n, name] of Object.entries(S.mut)) if (/o2\s*sensor\s*2|wide\s*band|wbo2/i.test(name)) return +n;
  return -1;
}
// A wideband read by the app itself (serial controller or the OpenPort 2.0 jack), not through the ECU.
const WB_PROTOS = { aem: 'AEM (9600 baud, text)', innovate: 'Innovate MTS (LC-1, LC-2, MTX-L)', plx: 'PLX iMFD (SM-AFR)' };
function wbExternal() { return S.wb.source === 'serial' || S.wb.source === 'op20'; }
function wbLabel() { return S.wb.source === 'op20' ? 'OpenPort 2.0 jack' : (S.wb.port || 'serial') + ' · ' + ({ aem: 'AEM', innovate: 'Innovate', plx: 'PLX' }[S.wb.proto] || ''); }
function wbAfrText() {
  const w = S.wbv;
  if (!w.fresh) return '--';
  if (w.status !== 0) return w.status === 1 ? 'warm' : w.status === 5 ? 'air' : 'err';
  return w.afr === null || w.afr === undefined ? '--' : Number(w.afr).toFixed(1);
}
function applyWb() {
  if (!S.coreAlive || POPOUT) return;
  if (S.wb.source === 'serial') send({ cmd: 'wbStart', source: 'serial', port: S.wb.port, proto: S.wb.proto });
  else if (S.wb.source === 'op20') send({ cmd: 'wbStart', source: 'op20', proto: 'innovate' });
  else send({ cmd: 'wbStop' });
}
function wbStatusText() {
  const w = S.wbv;
  if (!wbExternal()) return '';
  if (w.state === 'running' && w.fresh && w.status === 0) return 'Reading: ' + Number(w.afr).toFixed(2) + ' AFR · lambda ' + Number(w.lambda).toFixed(3);
  if (w.state === 'running' && w.fresh && w.statusText) return 'Controller: ' + w.statusText;
  return w.text || (w.state === 'running' ? 'Waiting for data…' : 'Not running.');
}
function onWideband(msg) {
  const was = S.wbv.state;
  S.wbv = msg;
  if (msg.fresh && msg.status === 0 && msg.afr !== null) {
    const now = performance.now() / 1000;
    S.whist.push({ t: now, v: { afr: msg.afr, lambda: msg.lambda } });
    while (S.whist.length && now - S.whist[0].t > HIST_S) S.whist.shift();
  }
  const a = document.getElementById('afrVal'); if (a && wbExternal()) a.textContent = wbAfrText();
  const s = document.getElementById('wbStatus'); if (s) { s.textContent = wbStatusText(); s.className = 'hint ' + (msg.state === 'error' || msg.state === 'nodata' ? 'bad' : msg.state === 'running' && msg.fresh ? 'ok' : ''); }
  const l = document.getElementById('lvWb'); if (l) l.textContent = wbAfrText();
  if (was !== msg.state && S.tab === 'logger') renderPage();
}
function wbRange() { const p = WB_PRESETS[S.wb.preset]; return p && p.a0 !== undefined ? [p.a0, p.a5] : [+S.wb.a0, +S.wb.a5]; }

function renderBar() {
  const [dot, text] = statusInfo();
  $('#bar').innerHTML =
    '<div class="appbar">' +
      '<div class="brand">' + LOGO + '<b>Evo Live Map</b><span class="ver">' + esc(S.version) + '</span></div>' +
      '<button class="btn ' + (S.connected ? 'stop' : 'go') + '" id="bConnect"' + (canConnect() ? '' : ' disabled') + '>' + connectLabel() + '</button>' +
      '<div class="pill"><span class="dot ' + dot + '"></span><span title="' + esc(text) + '">' + esc(text) + '</span></div>' +
      '<button class="btn' + (S.resetArmed ? ' warn' : '') + '" id="bReset"' + (S.connected ? '' : ' disabled') + ' title="Puts the live maps back to the values in the ROM">' + (S.resetArmed ? 'Click again to reset' : 'Reset RAM to ROM') + '</button>' +
      '<span class="spacer"></span>' +
      '<div class="afr"' + (wbIndex() >= 0 || wbExternal() ? '' : ' hidden') + '><span>' + (wbExternal() ? 'AFR · ' + esc(wbLabel()) : 'AFR · ECU wideband') + '</span><b id="afrVal">' + (wbExternal() ? wbAfrText() : '--') + '</b></div>' +
    '</div>';
  $('#bConnect').onclick = toggleConnect;
  $('#bReset').onclick = resetRam;
  updateLive(false);
}
function renderTabs() {
  $('#tabs').innerHTML = '<div class="tabs" role="tablist">' + TABS.map(([id, label]) =>
    '<button role="tab" aria-selected="' + (S.tab === id) + '" data-tab="' + id + '" class="' + (S.tab === id ? 'on' : '') + '">' + (id === 'logger' && S.logger.recording ? '<span class="recdot"></span>' : '') + esc(label) + '</button>').join('') + '</div>';
  $$('#tabs button').forEach(b => b.onclick = () => { S.tab = b.dataset.tab; store.set('tab', S.tab); renderTabs(); renderPage(); });
}
function toggleConnect() {
  if (S.connected) { send({ cmd: 'disconnect' }); addLog('info', 'Disconnecting…'); return; }
  S.connecting = true; S.failed = false;
  renderBar(); if (S.tab === 'connect') renderPage();
  send({ cmd: 'connect' });
}
function resetRam() {
  if (!S.resetArmed) {
    S.resetArmed = true; renderBar();
    setTimeout(() => { if (S.resetArmed) { S.resetArmed = false; renderBar(); } }, 3000);
    return;
  }
  S.resetArmed = false; renderBar();
  send({ cmd: 'resetRam' });
}

// ------------------------------------------------------------------ pages

function renderPage() {
  S.editing = false;
  const mon = S.tab === 'logger';            // the Logger tab keeps EvoScan values coming for its charts
  if (S.coreAlive && !POPOUT && mon !== S.lmon) { S.lmon = mon; send({ cmd: 'logMonitor', on: mon }); }
  const p = $('#page');
  if (S.tab === 'connect') { p.innerHTML = connectHtml(); bindConnect(); renderLog(); }
  else if (S.tab === 'live') { p.innerHTML = liveHtml(); bindLive(); }
  else if (S.tab === 'about') p.innerHTML = aboutHtml();
  else if (S.tab === 'logger') { p.innerHTML = loggerHtml(); bindLogger(); }
  else if (S.tab === 'patcher') { p.innerHTML = patcherHtml(); bindPatcher(); }
  else p.innerHTML = placeholderHtml(S.tab);
  $('#stripWrap').innerHTML = S.tab === 'live' ? '<div class="strip" id="strip"></div>' : '';
  if (S.sel) { const td = cellTd(S.sel); if (td) td.classList.add('sel'); }
  updateLive(true);
}

function connectHtml() {
  const lock = S.connected || S.connecting ? ' disabled' : '';
  const dev = S.devices.length ? S.devices.map((d, i) => opt(i, d.label, i === S.deviceIndex)).join('') : opt(-1, 'No adapter found', true);
  const models = S.models.map(m => opt(m.id, m.name, m.id === S.modelId)).join('');
  const protos = S.protos.length ? S.protos.map(p => opt(p.id, p.name, p.id === S.protoId)).join('') : opt('', 'Waiting for the ECU type…', true);
  const presets = Object.entries(WB_PRESETS).map(([k, p]) => opt(k, p.label, k === S.wb.preset)).join('');
  const custom = S.wb.source === 'ecu' && S.wb.preset === 'custom';
  return '<div class="setup"><div class="setup-inner">' +
    '<div class="col-main">' +
      '<h1>Connect to the ECU</h1>' +
      '<p class="lead">Three steps. Your choices are remembered, so next time you only press Connect ECU.</p>' +
      '<div class="card"><div class="card-h"><span class="num">1</span>Adapter' + (S.devices.length ? '<span class="ok">Found</span>' : '<span class="bad">Not found</span>') + '</div>' +
        '<label class="f">Cable<select id="selDev"' + lock + '>' + dev + '</select></label>' +
        (S.devices.length ? '' : '<div class="hint">Plug in the OpenPort. The list updates by itself.</div>') + '</div>' +
      '<div class="card"><div class="card-h"><span class="num">2</span>ECU</div><div class="grid">' +
        '<label class="f">ECU type<select id="selModel"' + lock + '>' + models + '</select></label>' +
        '<label class="f">RAM patch in the ROM<select id="selProto"' + lock + '>' + protos + '</select></label>' +
        (S.modelId === 1 ? '' : '<label class="f">K-line speed<select id="selBaud"' + lock + '>' + opt(0, 'Auto (15625, then 62500)', S.kbaud === 0) + opt(15625, '15625 (factory MUT speed)', S.kbaud === 15625) + opt(62500, '62500 (ROM set to 62500)', S.kbaud === 62500) + '</select></label>') +
      '</div></div>' +
      '<div class="card"><div class="card-h"><span class="num">3</span>Wideband <small>(optional)</small></div>' + wbCardHtml(presets, custom) + '</div>' +
      '<button class="btn ' + (S.connected ? 'stop' : 'go') + ' big" id="bConnect2"' + (canConnect() ? '' : ' disabled') + '>' + connectLabel() + '</button>' +
    '</div>' +
    '<div class="col-side">' +
      '<div class="logh">Connection log<label><input type="checkbox" id="chkTech"' + (S.showTech ? ' checked' : '') + '>Technical details</label></div>' +
      '<div class="log" id="log" role="log" aria-live="polite"></div>' +
    '</div></div></div>';
}
function wbCardHtml(presets, custom) {
  const src = S.wb.source;
  const srcSel = '<label class="f">Source<select id="selWbSrc">' +
    opt('ecu', 'From the ECU (rear O2 input)', src === 'ecu') +
    opt('serial', 'Wideband controller on a serial / USB port', src === 'serial') +
    opt('op20', 'OpenPort 2.0 wideband jack (Innovate)', src === 'op20') +
    opt('none', 'None', src === 'none') + '</select></label>';
  if (src === 'ecu')
    return '<div class="grid">' + srcSel + '<label class="f">Controller<select id="selWbPreset">' + presets + '</select></label></div>' +
      '<div class="grid"' + (custom ? '' : ' hidden') + '>' +
        '<label class="f">AFR at 0 V<input type="number" step="0.01" id="wbA0" value="' + esc(S.wb.a0) + '"></label>' +
        '<label class="f">AFR at 5 V<input type="number" step="0.01" id="wbA5" value="' + esc(S.wb.a5) + '"></label></div>' +
      '<div class="hint">Reads the wideband wired to the ECU\'s rear O2 input (the O2Sensor2 live value). It starts and stops with the ECU connection.</div>';
  if (src === 'serial') {
    const ports = S.wbPorts.some(p => p.port === S.wb.port) || !S.wb.port ? S.wbPorts : [{ port: S.wb.port, label: S.wb.port + ' (not connected)' }].concat(S.wbPorts);
    return '<div class="grid">' + srcSel +
        '<label class="f">Protocol<select id="selWbProto">' + Object.entries(WB_PROTOS).map(([k, l]) => opt(k, l, S.wb.proto === k)).join('') + '</select></label></div>' +
      '<div class="row"><label class="f grow">Port<select id="selWbPort">' + (ports.length ? (S.wb.port ? '' : opt('', 'Choose the port…', true)) + ports.map(p => opt(p.port, p.label, p.port === S.wb.port)).join('') : opt('', 'No serial ports found', true)) + '</select></label>' +
        '<button class="btn" id="bWbPorts" title="Look for serial ports again">Refresh</button></div>' +
      '<div class="hint" id="wbStatus">' + esc(wbStatusText()) + '</div>' +
      '<div class="hint">Read by this app, logged as its own AFR column, like EvoScan\'s serial wideband. AEM: the gauge\'s blue serial wire (9600 baud). Innovate: the MTS serial out (19200). PLX: needs PLX\'s own USB cable (its 3.3 V signal is not RS-232).</div>';
  }
  if (src === 'op20')
    return '<div class="grid">' + srcSel + '<div></div></div>' +
      '<div class="hint" id="wbStatus">' + esc(wbStatusText()) + '</div>' +
      '<div class="hint">Innovate MTS controllers (LC-1, LC-2, MTX-L) plugged into the OpenPort 2.0\'s 2.5 mm jack. Choose the OpenPort 2.0 as the adapter in step 1. ' + (S.wbOp20 ? 'An OpenPort 2.0 is selected.' : 'The selected adapter is not an OpenPort 2.0 (the OpenPort 1.3 has no jack).') + '</div>';
  return '<div class="grid">' + srcSel + '<div></div></div><div class="hint">No wideband. Logs and the AFR readout leave it out.</div>';
}
function bindConnect() {
  const on = (id, ev, f) => { const e = document.getElementById(id); if (e) e.addEventListener(ev, f); };
  on('selDev', 'change', e => selectDevice(+e.target.value));
  on('selModel', 'change', e => { S.modelId = +e.target.value; store.set('modelId', S.modelId); S.protos = []; send({ cmd: 'setModel', id: S.modelId }); });
  on('selProto', 'change', e => { S.protoId = +e.target.value; store.set('protoId', S.protoId); send({ cmd: 'setProto', id: S.protoId }); });
  on('selBaud', 'change', e => { S.kbaud = +e.target.value; store.set('kbaud', S.kbaud); send({ cmd: 'setBaud', baud: S.kbaud }); });
  on('selWbSrc', 'change', e => { S.wb.source = e.target.value; saveWb(true); if (S.wb.source === 'serial') send({ cmd: 'wbPorts' }); applyWb(); });
  on('selWbProto', 'change', e => { S.wb.proto = e.target.value; saveWb(false); applyWb(); });
  on('selWbPort', 'change', e => { S.wb.port = e.target.value; saveWb(false); applyWb(); });
  on('bWbPorts', 'click', () => send({ cmd: 'wbPorts' }));
  on('selWbPreset', 'change', e => { S.wb.preset = e.target.value; saveWb(true); });
  on('wbA0', 'change', e => { S.wb.a0 = +e.target.value; saveWb(false); });
  on('wbA5', 'change', e => { S.wb.a5 = +e.target.value; saveWb(false); });
  on('chkTech', 'change', e => { S.showTech = e.target.checked; store.set('showTech', S.showTech); renderLog(); });
  on('bConnect2', 'click', toggleConnect);
}
function saveWb(rerender) { store.set('wb', S.wb); renderBar(); if (rerender) renderPage(); }
function selectDevice(i) {
  setTimeout(() => send({ cmd: 'wbPorts' }), 300);
  if (i < 0 || i >= S.devices.length) return;
  S.deviceIndex = i; S.deviceId = S.devices[i].id; store.set('deviceId', S.deviceId);
  send({ cmd: 'selectDevice', index: i });
  renderBar();
}

function visibleMaps() {
  const idx = S.open.map(n => S.maps.findIndex(m => m.name === n)).filter(i => i >= 0 && !S.popped.has(i));
  const lim = { '1': 1, '2h': 2, '2v': 2, '4': 4 }[S.layout];
  return lim ? idx.slice(0, lim) : idx;
}
function gridCols(n) {
  if (S.layout === '1' || S.layout === '2v') return 1;
  if (S.layout === '2h' || S.layout === '4') return Math.min(2, n);
  return Math.max(1, Math.ceil(Math.sqrt(n)));
}
function liveHtml() {
  const cats = {};
  S.maps.forEach((m, i) => { const c = m.category || 'Other'; (cats[c] = cats[c] || []).push(i); });
  const list = S.maps.length
    ? Object.entries(cats).map(([c, ids]) => '<div class="cat">' + esc(c) + '</div>' + ids.map(i => {
        const m = S.maps[i];
        return '<label class="mapitem" title="' + esc(m.name) + ' · RAM ' + esc(m.addr) + '"><input type="checkbox" data-open="' + i + '"' + (S.open.includes(m.name) ? ' checked' : '') + '><span class="nm">' + esc(m.name) + '</span>' + (S.popped.has(i) ? '<span class="po">own window</span>' : '') + '</label>';
      }).join('')).join('')
    : '<div class="hint">' + (S.connected ? 'This ROM\'s definition file has no live maps.' : 'Connect to the ECU to load the maps.') + '</div>';
  const vis = visibleMaps();
  let work;
  if (!S.connected || !S.maps.length) work = '<div class="empty">' + (S.connected ? 'This ROM\'s definition file has no live (RAM) maps.' : 'Not connected.<br>Connect on the Connect &amp; Setup tab, or press Connect ECU at the top.') + '</div>';
  else if (!vis.length) work = '<div class="empty">Tick a map in the list to show it here.</div>';
  else work = '<div class="panes" style="grid-template-columns: repeat(' + gridCols(vis.length) + ', minmax(0, 1fr))">' + vis.map(paneHtml).join('') + '</div>';
  return '<div class="side">' +
      '<div><div class="sect">Layout</div><div class="layouts">' + LAYOUTS.map(([id, s, l]) => '<button data-layout="' + id + '" class="' + (S.layout === id ? 'on' : '') + '" title="' + l + '" aria-label="' + l + '">' + s + '</button>').join('') + '</div></div>' +
      '<div><div class="sect">Live maps in RAM</div>' + list + '</div>' +
      '<div class="help"><b>How to edit live</b>' +
        '<div>1. Tick maps to show them. The pop-out button opens one in its own window.</div>' +
        '<div>2. The <span class="k-teal">teal</span> cell is where the engine is now.</div>' +
        '<div>3. Click a cell, type a value, press Enter. It goes to the ECU\'s RAM at once. PgUp / PgDn step the value by the Step set on the map (Shift: ten steps).</div>' +
        '<div>To change an area: drag across cells, Shift+click or Shift+arrows to extend, Ctrl+click to add single cells, click a row or column header for a whole line, Ctrl+A for the whole map. PgUp / PgDn then step every selected cell. Typing a value sets them all; start with + to add (+0.5 or +-2), * to multiply (*1.05) or / to divide.</div>' +
        '<div>4. An <span class="k-amber">amber</span> bar marks cells you changed. RAM is lost at key-off: copy final values into your ROM in ECUFlash.</div>' +
      '</div></div>' +
    '<div class="work">' + work + '</div>';
}
function paneHtml(i) {
  const m = S.maps[i];
  const tools = POPOUT ? '' :
    '<button class="ib" data-pop="' + i + '" title="Pop out to its own window" aria-label="Pop out to its own window">' + I_POP + '</button>' +
    '<button class="ib" data-close="' + i + '" title="Close" aria-label="Close map">' + I_X + '</button>';
  return '<div class="pane" data-map="' + i + '"><div class="pane-h"><span class="ttl" title="' + esc(m.name) + '">' + esc(m.name) + '</span><span class="cat2">' + esc(m.category) + '</span><span class="live" id="lv-' + i + '"></span>' + stepControlHtml(i) + tools + '</div>' +
    '<div class="scroll"><table class="mt" id="mt-' + i + '">' + tableHtml(m, i) + '</table></div></div>';
}
function tableHtml(m, i) {
  const ed = S.edited[i] || new Set();
  let h = '<tr><th class="corner" title="' + esc(m.yName) + ' / ' + esc(m.xName) + '">' + esc(shortName(m.yName)) + '</th>' + m.x.map((v, c) => '<th data-xc="' + c + '">' + fmt(v, m.xFormat) + '</th>').join('') + '</tr>';
  for (let r = 0; r < m.rows; r++) {
    h += '<tr><th class="rh" data-yr="' + r + '">' + (m.rows > 1 ? fmt(m.y[r], m.yFormat) : '') + '</th>';
    for (let c = 0; c < m.cols; c++) {
      const k = r * m.cols + c, v = m.cells[k];
      const pv = cellValue(i, k), cls = [ed.has(k) ? 'ed' : '', isSelected(i, r, c) ? 'sel' : '', S.sel && S.sel.map === i && S.sel.row === r && S.sel.col === c ? 'cur' : '', pv !== v ? 'pd' : ''].filter(Boolean).join(' ');
      h += '<td data-r="' + r + '" data-c="' + c + '"' + (cls ? ' class="' + cls + '"' : '') + ' style="background:' + cellBg(m, pv) + '">' + fmt(pv, m.format) + '</td>';
    }
    h += '</tr>';
  }
  return h;
}
function bindLive() {
  $$('#page [data-layout]').forEach(b => b.onclick = () => { S.layout = b.dataset.layout; store.set('layout', S.layout); renderPage(); });
  $$('#page [data-open]').forEach(cb => cb.onchange = () => {
    const m = S.maps[+cb.dataset.open];
    if (cb.checked) { if (!S.open.includes(m.name)) S.open.push(m.name); } else S.open = S.open.filter(n => n !== m.name);
    store.set('openMaps', S.open); renderPage();
  });
  $$('#page [data-pop]').forEach(b => b.onclick = () => popOut(+b.dataset.pop));
  $$('#page [data-close]').forEach(b => b.onclick = () => {
    const m = S.maps[+b.dataset.close];
    S.open = S.open.filter(n => n !== m.name); store.set('openMaps', S.open); renderPage();
  });
  bindTables();
}
function bindTables() {
  $$('table.mt').forEach(tb => {
    const map = +tb.id.slice(3);
    tb.addEventListener('mousedown', e => {
      if (e.button !== 0) return;
      const th = e.target.closest('th'), td = e.target.closest('td');
      if (td && td.querySelector('input')) return;
      e.preventDefault();                       // no text selection while dragging
      if (th) { selectHeader(map, th, e.shiftKey); return; }
      if (!td) return;
      const r = +td.dataset.r, c = +td.dataset.c;
      if (e.ctrlKey || e.metaKey) toggleCell(map, r, c);
      else if (e.shiftKey && S.anchor && S.anchor.map === map) selectRect(map, S.anchor.row, S.anchor.col, r, c);
      else { select(map, r, c); dragFrom = { map, row: r, col: c }; }
    });
    tb.addEventListener('mouseover', e => {
      if (!dragFrom || dragFrom.map !== map || !(e.buttons & 1)) return;
      const td = e.target.closest('td'); if (!td) return;
      selectRect(map, dragFrom.row, dragFrom.col, +td.dataset.r, +td.dataset.c);
    });
    tb.addEventListener('dblclick', e => { if (e.target.closest('td')) startEdit(); });
  });
  $$('[data-step]').forEach(inp => bindStep(+inp.dataset.step));
}
let dragFrom = null;
document.addEventListener('mouseup', () => { dragFrom = null; });
function popOut(i) {
  S.popped.add(i);
  invoke('open_map_window', { index: i, title: S.maps[i].name + ' · Evo Live Map' }).catch(err => {
    S.popped.delete(i); addLog('warn', 'Could not open the window: ' + err); renderPage();
  });
  renderPage();
}
function aboutHtml() {
  return '<div class="placeholder"><div class="card"><div class="card-h">' + LOGO + 'Evo Live Map <span class="ver">' + esc(S.version) + '</span></div>' +
    '<div>A new front end for <b>livemap</b> by eulle@ya.ru (DowJhob). Underneath it is the same livemap engine with OpenPort, J2534 and DMA support, running as <code>livemap-core</code>.</div>' +
    '<div>DMA logging for Mitsubishi by John Banks (jcsbanks) on evolutionM.net. Stock-DMA protocol by Orion4096 (nanner55). Tephra v7 and TephraX ROM mods by Tephra.</div>' +
    '<div>Version 2.0 fork: <code>github.com/0-0-1-0-1-0-1-0/Evo-live-map</code>. Original project: <code>github.com/DowJhob/Evo-live-map</code>.</div>' +
    '<div class="hint">Definition files are read from the <code>core\\xml</code> folder next to this app. Name them after the ROM ID, for example <code>8859F715-elm.xml</code>.</div></div></div>';
}
function placeholderHtml(tab) {
  const n = tab === 'logger' ? 'Logger' : 'Patcher';
  return '<div class="placeholder"><div class="card"><div class="card-h">' + n + '</div><div>' + n + ' is not in the new interface yet. It is still in the classic livemap.exe.</div><div class="hint">It comes after the Live Map.</div></div></div>';
}

// ------------------------------------------------------------------ cells: select, edit, write

function clearSel() { S.sel = null; S.anchor = null; S.selKeys = new Set(); S.pend = {}; }
function cellTd(sel) {
  const tb = document.getElementById('mt-' + sel.map);
  return tb && tb.querySelector('td[data-r="' + sel.row + '"][data-c="' + sel.col + '"]');
}
function isSelected(map, row, col) {
  if (!S.sel || S.sel.map !== map) return false;
  return S.selKeys.has(row * S.maps[map].cols + col);
}
// Redraws the selection marks of one map (or of the old and new map when the cursor moves between maps).
function paintSel(maps) {
  for (const map of new Set(maps)) {
    const tb = document.getElementById('mt-' + map); if (!tb) continue;
    tb.querySelectorAll('td.sel, td.cur').forEach(td => td.classList.remove('sel', 'cur'));
    if (!S.sel || S.sel.map !== map) continue;
    const cols = S.maps[map].cols;
    for (const k of S.selKeys) {
      const td = tb.querySelector('td[data-r="' + Math.floor(k / cols) + '"][data-c="' + (k % cols) + '"]');
      if (td) td.classList.add('sel');
    }
    const cur = cellTd(S.sel);
    if (cur) cur.classList.add('cur');
  }
}
function setSel(map, row, col, keys, keepAnchor) {
  if (S.editing) commitEdit();
  const old = S.sel ? S.sel.map : map;
  S.sel = { map, row, col };
  if (!keepAnchor || !S.anchor || S.anchor.map !== map) S.anchor = { map, row, col };
  S.selKeys = keys;
  paintSel([old, map]);
  const td = cellTd(S.sel);
  if (td) td.scrollIntoView({ block: 'nearest', inline: 'nearest' });
}
function select(map, row, col) {
  setSel(map, row, col, new Set([row * S.maps[map].cols + col]), false);
}
function rectKeys(map, r0, c0, r1, c1) {
  const cols = S.maps[map].cols, keys = new Set();
  for (let r = Math.min(r0, r1); r <= Math.max(r0, r1); r++)
    for (let c = Math.min(c0, c1); c <= Math.max(c0, c1); c++) keys.add(r * cols + c);
  return keys;
}
function selectRect(map, r0, c0, r1, c1) {
  setSel(map, r1, c1, rectKeys(map, r0, c0, r1, c1), true);
  if (!S.anchor || S.anchor.map !== map || S.anchor.row !== r0 || S.anchor.col !== c0) S.anchor = { map, row: r0, col: c0 };
}
function toggleCell(map, row, col) {
  const k = row * S.maps[map].cols + col;
  const keys = S.sel && S.sel.map === map ? new Set(S.selKeys) : new Set();
  if (keys.has(k) && keys.size > 1) keys.delete(k); else keys.add(k);
  setSel(map, row, col, keys, false);
}
// A click on a column (axis) or row header selects that whole column or row; Shift adds to the selection.
function selectHeader(map, th, add) {
  const m = S.maps[map];
  const keys = add && S.sel && S.sel.map === map ? new Set(S.selKeys) : new Set();
  if (th.dataset.xc !== undefined) { const c = +th.dataset.xc; for (let r = 0; r < m.rows; r++) keys.add(r * m.cols + c); setSel(map, 0, c, keys, false); }
  else if (th.dataset.yr !== undefined) { const r = +th.dataset.yr; for (let c = 0; c < m.cols; c++) keys.add(r * m.cols + c); setSel(map, r, 0, keys, false); }
  else if (th.classList.contains('corner')) selectRect(map, 0, 0, m.rows - 1, m.cols - 1);
}

// ---- step size per map: the definition file's step by default, or a value / percentage set on the map
function defaultStep(m) { return m.inc > 0 ? m.inc : Math.pow(10, -decimals(m.format)); }
function stepOf(m) {
  const s = S.steps[m.name];
  if (s && isFinite(s.v) && s.v > 0) return { v: s.v, mode: s.mode === 'pct' ? 'pct' : 'abs' };
  return { v: defaultStep(m), mode: 'abs' };
}
function saveStep(m, st) { S.steps[m.name] = st; store.set('steps', S.steps); }
function stepControlHtml(i) {
  const m = S.maps[i], st = stepOf(m);
  return '<span class="stepc" id="stepc-' + i + '" title="How much PgUp / PgDn change the selected cells. Shift+PgUp / PgDn: ten steps.">Step' +
    '<input data-step="' + i + '" type="text" inputmode="decimal" aria-label="Step size for ' + esc(m.name) + '" value="' + esc(String(st.v)) + '">' +
    '<select data-stepmode="' + i + '" aria-label="Step unit">' + opt('abs', '± value', st.mode === 'abs') + opt('pct', '%', st.mode === 'pct') + '</select></span>';
}
function bindStep(i) {
  const inp = document.querySelector('[data-step="' + i + '"]'), sel = document.querySelector('[data-stepmode="' + i + '"]');
  if (inp) inp.onchange = () => {
    const m = S.maps[i], st = stepOf(m), v = parseFloat(String(inp.value).replace(',', '.'));
    if (isFinite(v) && v > 0) st.v = v; else inp.value = st.v;
    saveStep(m, st);
  };
  if (inp) inp.onkeydown = e => { if (e.key === 'Enter') { e.preventDefault(); inp.blur(); } };
  if (sel) sel.onchange = () => {
    const m = S.maps[i], st = stepOf(m);
    st.mode = sel.value === 'pct' ? 'pct' : 'abs';
    st.v = st.mode === 'pct' ? 1 : defaultStep(m);
    saveStep(m, st);
    const el = document.getElementById('stepc-' + i);
    if (el) { el.outerHTML = stepControlHtml(i); bindStep(i); }
  };
}

// ---- editing
function startEdit(seed) {
  if (!S.sel || !S.connected || S.editing) return;
  const td = cellTd(S.sel); if (!td) return;
  const m = S.maps[S.sel.map], k = S.sel.row * m.cols + S.sel.col;
  S.editing = true;
  const n = S.selKeys.size;
  // The box floats over the cell; the cell keeps its (hidden) text so the column doesn't change width while typing.
  td.classList.add('editing');
  td.innerHTML = '<span class="ghost">' + esc(td.textContent) + '</span><input type="text" size="1" inputmode="decimal" aria-label="' + (n > 1 ? 'New value for ' + n + ' cells (+x adds, *x multiplies, /x divides)' : 'New value') + '" value="' + esc(seed !== undefined ? seed : fmt(cellValue(S.sel.map, k), m.format)) + '">';
  const inp = td.querySelector('input');
  inp.focus();
  if (seed === undefined) inp.select(); else inp.setSelectionRange(inp.value.length, inp.value.length);
  inp.addEventListener('keydown', e => {
    e.stopPropagation();
    if (e.key === 'Enter') { e.preventDefault(); commitEdit(); }
    else if (e.key === 'Escape') { e.preventDefault(); cancelEdit(); }
    else if (e.key === 'Tab') { e.preventDefault(); commitEdit(); moveSel(0, e.shiftKey ? -1 : 1, false); }
  });
  inp.addEventListener('blur', () => { if (S.editing) commitEdit(); });
}
function cancelEdit() { if (!S.editing) return; S.editing = false; refreshCell(S.sel.map, S.sel.row, S.sel.col); }
function commitEdit() {
  if (!S.editing) return;
  S.editing = false;
  const td = cellTd(S.sel), inp = td && td.querySelector('input');
  const raw = inp ? inp.value.trim().replace(/,/g, '.') : '';
  const { map, row, col } = S.sel;
  refreshCell(map, row, col);
  if (raw === '') return;
  // "+x" adds, "*x" multiplies, "/x" divides; anything else is the new value.
  const op = /^[+*/]/.test(raw) ? raw[0] : '=';
  const v = parseFloat(op === '=' ? raw : raw.slice(1));
  if (!isFinite(v) || (op === '/' && v === 0)) { addLog('warn', '"' + raw + '" is not a number.'); return; }
  const f = op === '+' ? (x => x + v) : op === '*' ? (x => x * v) : op === '/' ? (x => x / v) : (() => v);
  applyToSelection(map, f, false);
}
// Value of a cell as last sent (if a write is on its way), else as confirmed by the ECU.
function cellValue(map, k) {
  const p = S.pend[map];
  return p && p.has(k) ? p.get(k).v : S.maps[map].cells[k];
}
// Applies f to every selected cell. Out-of-range results are refused (typed values) or held at the
// definition file's limit (stepping), so a step never goes past min / max.
function applyToSelection(map, f, clamp) {
  const m = S.maps[map]; if (!m || !S.connected) return;
  const ranged = m.max > m.min;
  let sent = 0, held = 0, refused = 0;
  const keys = S.sel && S.sel.map === map ? [...S.selKeys] : [];
  for (const k of keys) {
    const old = cellValue(map, k);
    let v = +Number(f(old)).toFixed(6);
    if (!isFinite(v)) { refused++; continue; }
    if (ranged && (v < m.min || v > m.max)) {
      if (!clamp) { refused++; continue; }
      v = Math.max(m.min, Math.min(m.max, v)); held++;
    }
    if (v === old) continue;
    writeCell(map, Math.floor(k / m.cols), k % m.cols, v);
    sent++;
  }
  if (refused) addLog('warn', refused + (refused === 1 ? ' cell was' : ' cells were') + ' not written: outside the range for ' + m.name + ' (' + m.min + ' to ' + m.max + ').');
  if (held) addLog('info', held + (held === 1 ? ' cell is' : ' cells are') + ' held at the limit of ' + m.name + ' (' + m.min + ' to ' + m.max + ').');
  return sent;
}
function writeCell(map, row, col, v) {
  const m = S.maps[map], k = row * m.cols + col;
  const pm = S.pend[map] || (S.pend[map] = new Map()), e = pm.get(k);
  pm.set(k, { v, n: (e ? e.n : 0) + 1 });
  send({ cmd: 'writeCell', map, row, col, value: v });
  refreshCell(map, row, col);
}
function refreshCell(map, row, col) {
  const m = S.maps[map], tb = document.getElementById('mt-' + map); if (!m || !tb) return;
  const td = tb.querySelector('td[data-r="' + row + '"][data-c="' + col + '"]'); if (!td) return;
  const k = row * m.cols + col, pending = !!(S.pend[map] && S.pend[map].has(k)), v = cellValue(map, k);
  td.classList.remove('editing');
  td.textContent = fmt(v, m.format);
  td.style.background = cellBg(m, v);
  td.classList.toggle('ed', !!(S.edited[map] && S.edited[map].has(k)));
  td.classList.toggle('pd', pending);
  td.classList.toggle('lv', m._lr === row && m._lc === col);
  td.classList.toggle('sel', isSelected(map, row, col));
  td.classList.toggle('cur', !!S.sel && S.sel.map === map && S.sel.row === row && S.sel.col === col);
}
function moveSel(dr, dc, extend) {
  if (!S.sel) return;
  const m = S.maps[S.sel.map];
  const r = Math.max(0, Math.min(m.rows - 1, S.sel.row + dr)), c = Math.max(0, Math.min(m.cols - 1, S.sel.col + dc));
  if (extend && S.anchor && S.anchor.map === S.sel.map) selectRect(S.sel.map, S.anchor.row, S.anchor.col, r, c);
  else select(S.sel.map, r, c);
}
function step(dir, times) {
  if (!S.sel || !S.connected) return;
  const m = S.maps[S.sel.map], st = stepOf(m), n = dir * (times || 1);
  // A percent step is that percent of the current value: +5% of 20 is 21, -5% of 20 is 19.
  const f = st.mode === 'pct' ? (x => x * (1 + n * st.v / 100)) : (x => x + n * st.v);
  applyToSelection(S.sel.map, f, true);
}
document.addEventListener('keydown', e => {
  if (S.editing || !S.sel || (S.tab !== 'live' && !POPOUT)) return;
  if (e.target && /^(INPUT|SELECT|TEXTAREA)$/.test(e.target.tagName)) return;
  const k = e.key, sh = e.shiftKey;
  if (k === 'ArrowUp') moveSel(-1, 0, sh);
  else if (k === 'ArrowDown') moveSel(1, 0, sh);
  else if (k === 'ArrowLeft') moveSel(0, -1, sh);
  else if (k === 'ArrowRight') moveSel(0, 1, sh);
  else if (k === 'Enter' || k === 'F2') startEdit();
  else if (k === 'PageUp') step(1, sh ? 10 : 1);
  else if (k === 'PageDown') step(-1, sh ? 10 : 1);
  else if (k === 'Escape') select(S.sel.map, S.sel.row, S.sel.col);
  else if ((e.ctrlKey || e.metaKey) && (k === 'a' || k === 'A')) { const m = S.maps[S.sel.map]; selectRect(S.sel.map, 0, 0, m.rows - 1, m.cols - 1); }
  else if (!e.ctrlKey && !e.metaKey && !e.altKey && /^[0-9.\-+*/]$/.test(k)) startEdit(k);
  else return;
  e.preventDefault();
});
function onCellWritten(p) {
  const m = S.maps[p.map]; if (!m) return;
  const k = p.row * m.cols + p.col;
  // One reply comes back per write, in order. The cell shows the newest value sent until every reply is in.
  const pend = S.pend[p.map], e = pend && pend.get(k);
  if (e && --e.n <= 0) pend.delete(k);
  if (p.ok === false) {
    // Refused or not confirmed by a read-back: the cell keeps the last value the ECU confirmed.
    if (pend) pend.delete(k);
    refreshCell(p.map, p.row, p.col);
    return;
  }
  m.cells[k] = p.value;
  m._lo = Math.min(m._lo, p.value); m._hi = Math.max(m._hi, p.value);
  editedSet(p.map).add(k);
  if (!(S.editing && S.sel && S.sel.map === p.map && S.sel.row === p.row && S.sel.col === p.col)) refreshCell(p.map, p.row, p.col);
  updateLive(false);
}

// ------------------------------------------------------------------ live values

let liveQueued = false;
function onLive(v) {
  S.live = v;
  pushHistory(v);
  if (!liveQueued) { liveQueued = true; requestAnimationFrame(() => { liveQueued = false; updateLive(false); }); }
}
function updateLive(force) {
  const v = S.live;
  if (v.length) {
    for (let i = 0; i < S.maps.length; i++) {
      const m = S.maps[i], tb = document.getElementById('mt-' + i);
      if (!tb || m.xMut < 0 || m.xMut >= v.length) continue;
      const c = nearest(m.x, v[m.xMut]);
      const r = (m.rows > 1 && m.yMut >= 0 && m.yMut < v.length) ? nearest(m.y, v[m.yMut]) : 0;
      if (force || r !== m._lr || c !== m._lc || !tb.querySelector('td.lv')) {
        tb.querySelectorAll('.lv, .lvh').forEach(e => e.classList.remove('lv', 'lvh'));
        const td = tb.querySelector('td[data-r="' + r + '"][data-c="' + c + '"]'); if (td) td.classList.add('lv');
        const xh = tb.querySelector('th[data-xc="' + c + '"]'); if (xh) xh.classList.add('lvh');
        const yh = tb.querySelector('th[data-yr="' + r + '"]'); if (yh && m.rows > 1) yh.classList.add('lvh');
        m._lr = r; m._lc = c;
      }
      const lt = document.getElementById('lv-' + i);
      if (lt) lt.textContent = 'now ' + (m.rows > 1 && m.yMut >= 0 && m.yMut < v.length ? fmt(v[m.yMut], m.yFormat) + ' · ' : '') + fmt(v[m.xMut], m.xFormat);
    }
  }
  const strip = document.getElementById('strip');
  if (strip) {
    const items = Object.entries(S.mut).sort((a, b) => a[0] - b[0]).filter(([n]) => +n < v.length)
      .map(([n, name]) => '<span><i>' + esc(name) + '</i>' + fmtLive(v[+n]) + '</span>').join('');
    const ed = Object.values(S.edited).reduce((a, s) => a + s.size, 0);
    strip.innerHTML = (items || '<span class="hint">' + (S.connected ? 'Waiting for live values…' : 'Live values appear here when connected.') + '</span>') +
      '<span class="note">' + (ed ? ed + ' cell' + (ed > 1 ? 's' : '') + ' changed in RAM this session' : '') + '</span>';
  }
  const afr = document.getElementById('afrVal');
  if (afr && wbExternal()) afr.textContent = wbAfrText();
  else if (afr) {
    const wi = wbIndex();
    if (wi >= 0 && wi < v.length) { const [a0, a5] = wbRange(); const volts = Math.max(0, Math.min(5, v[wi])); afr.textContent = (a0 + (a5 - a0) * volts / 5).toFixed(1); }
    else afr.textContent = '--';
  }
  if (S.tab === 'logger' && !POPOUT) updateLoggerLive();
}

// ------------------------------------------------------------------ messages from the core

function onCore(payload) {
  let msg;
  try { msg = typeof payload === 'string' ? JSON.parse(payload) : payload; } catch (e) { return; }
  if (!msg || !msg.type) return;
  switch (msg.type) {
    case 'ready':
      S.coreAlive = true; S.version = msg.version || '';
      if (!POPOUT) { send({ cmd: 'hello' }); renderBar(); }
      break;
    case 'hello':
      S.coreAlive = true; S.version = msg.version || S.version; S.models = msg.models || [];
      if (POPOUT) break;
      if (S.models.length && !S.models.some(m => m.id === S.modelId)) S.modelId = S.models[0].id;
      send({ cmd: 'setModel', id: S.modelId });
      send({ cmd: 'setBaud', baud: S.kbaud });
      send({ cmd: 'logFiles' });
      send({ cmd: 'wbPorts' });
      applyWb();
      S.lmon = S.tab === 'logger'; send({ cmd: 'logMonitor', on: S.lmon });
      renderBar(); if (S.tab === 'connect') renderPage();
      break;
    case 'devices': onDevices(msg.items || []); break;
    case 'protos':
      S.protos = msg.items || [];
      if (POPOUT) break;
      if (!S.protos.some(p => p.id === S.protoId)) { const jc = S.protos.find(p => /jcsbanks/i.test(p.name)); S.protoId = S.protos.length ? (jc || S.protos[0]).id : null; }
      if (S.protoId !== null) { store.set('protoId', S.protoId); send({ cmd: 'setProto', id: S.protoId }); }
      renderBar(); if (S.tab === 'connect') renderPage();
      break;
    case 'status': onStatus(msg); break;
    case 'maps': onMaps(msg); break;
    case 'live': onLive(msg.v || []); break;
    case 'cellWritten': onCellWritten(msg); break;
    case 'logger': {
      if (POPOUT) break;
      const was = S.logger.recording;
      S.logger = msg;
      if (was !== msg.recording) { renderTabs(); if (S.tab === 'logger') renderPage(); }
      else if (S.tab === 'logger') updateLoggerLive();
      break;
    }
    case 'patcher':
      if (POPOUT) break;
      S.patcher = msg;
      if (S.patchSel && !msg.patches.some(p => p.name === S.patchSel)) S.patchSel = null;
      if (!S.patchSel && msg.patches.length) S.patchSel = msg.patches[0].name;
      if (S.tab === 'patcher') renderPage();
      break;
    case 'log': if (!POPOUT) addLog(msg.level, msg.text); break;
    case 'logChannels': if (!POPOUT) onLogChannels(msg); break;
    case 'logValues': if (!POPOUT) onLogValues(msg); break;
    case 'wideband': if (!POPOUT) onWideband(msg); break;
    case 'wbPorts':
      if (POPOUT) break;
      S.wbPorts = msg.items || []; S.wbOp20 = !!msg.op20;
      if (S.tab === 'connect' && !document.activeElement?.matches?.('select')) renderPage();
      break;
    case 'coreExit':
      S.coreAlive = false; S.connected = false; S.connecting = false;
      if (!POPOUT) { addLog('warn', 'livemap-core stopped. Restart the app to reconnect.'); renderBar(); }
      break;
  }
}
function onDevices(items) {
  S.devices = items;
  if (POPOUT) return;
  let i = items.findIndex(d => d.id === S.deviceId);
  if (i < 0) i = items.length ? 0 : -1;
  S.deviceIndex = i;
  if (i >= 0 && !S.connected) { S.deviceId = items[i].id; send({ cmd: 'selectDevice', index: i }); }
  addLog('info', items.length ? 'Adapter' + (items.length > 1 ? 's' : '') + ' found: ' + items.map(d => d.label).join(', ') : 'No adapter found. Plug in the cable.');
  renderBar(); if (S.tab === 'connect') renderPage();
}
function onStatus(msg) {
  const was = S.connected;
  S.connected = !!msg.connected; S.connecting = false; S.failed = !!msg.failed;
  if (msg.romId) S.romId = msg.romId;
  if (!S.connected) { S.live = []; if (was) { S.maps = []; clearSel(); } }
  if (POPOUT) { renderPopout(); return; }
  if (S.failed) addLog('warn', 'Could not connect. Check that the ignition is ON and the cable is seated, then see the messages above.');
  if (!S.connected && was) { S.popped.clear(); addLog('info', 'Disconnected from the ECU.'); }
  renderBar();
  if (S.connected && !was) { S.tab = 'live'; store.set('tab', 'live'); renderTabs(); }
  renderPage();
}
function onMaps(msg) {
  S.maps = msg.items || []; S.maps.forEach(prep); S.mut = msg.mut || {};
  S.edited = {}; clearSel();
  if (POPOUT) { renderPopout(); return; }
  if (msg.reset) addLog('info', 'Live maps reloaded from the ECU.');
  const names = S.maps.map(m => m.name);
  S.open = S.open.filter(n => names.includes(n));
  if (!S.open.length) S.open = names.slice(0, 4);
  store.set('openMaps', S.open);
  renderBar(); renderPage();
}

// ------------------------------------------------------------------ pop-out windows

function snapshot() {
  return { maps: S.maps, mut: S.mut, live: S.live, connected: S.connected, wb: S.wb,
           edited: Object.fromEntries(Object.entries(S.edited).map(([k, s]) => [k, Array.from(s)])) };
}
function applySnapshot(p) {
  S.maps = p.maps || []; S.maps.forEach(prep); S.mut = p.mut || {}; S.live = p.live || []; S.connected = !!p.connected;
  S.edited = {}; for (const [k, a] of Object.entries(p.edited || {})) S.edited[k] = new Set(a);
}
function renderPopout() {
  const i = window.__MAP_INDEX__, m = S.maps[i];
  S.editing = false;
  $('#page').innerHTML = m ? paneHtml(i) : '<div class="empty">' + (S.connected ? 'Loading the map…' : 'Not connected.<br>This window shows the map again when the ECU is connected.') + '</div>';
  if (m) { document.title = m.name + ' · Evo Live Map'; bindTables(); if (S.sel) { const td = cellTd(S.sel); if (td) td.classList.add('sel'); } }
  updateLive(true);
}

// ------------------------------------------------------------------ logger

const HIST_S = 120;
const I_CHART = '<svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" aria-hidden="true"><path d="M3 3v18h18M7 15l4-4 3 3 6-6"/></svg>';
function pushHistory(v) {          // live RAM values
  const now = performance.now() / 1000;
  S.hist.push({ t: now, v: v });
  while (S.hist.length && now - S.hist[0].t > HIST_S) S.hist.shift();
}
function pushEvoHistory(v) {       // EvoScan channels
  const now = performance.now() / 1000;
  S.ehist.push({ t: now, v: v });
  while (S.ehist.length && now - S.ehist[0].t > HIST_S) S.ehist.shift();
}
function mutList() { return Object.entries(S.mut).map(([n, name]) => ({ n: +n, name })).sort((a, b) => a.n - b.n); }
function fmtDur(s) { s = Math.floor(s || 0); const m = Math.floor(s / 60); return m + ':' + String(s % 60).padStart(2, '0'); }
function fmtVal(v) { return v === null || v === undefined || !isFinite(v) ? '--' : fmtLive(v); }
function chartId(k) { return 'k' + Array.from(k).map(c => c.charCodeAt(0).toString(36)).join(''); }
// Chart keys: 'es:<LogReference>' for EvoScan channels, 'ram:<n>' for the live RAM values.
function chartInfo(k) {
  if (k === 'wb:afr') return wbExternal() ? { name: 'Wideband AFR · ' + wbLabel(), unit: 'AFR', hist: S.whist, get: v => v.afr } : null;
  if (k.startsWith('es:')) {
    const ref = k.slice(3), c = S.lc.items.find(i => i.ref === ref);
    return c ? { name: c.name, unit: c.unit, hist: S.ehist, get: v => v[ref] } : null;
  }
  const n = +k.slice(4);
  return S.mut[n] !== undefined ? { name: S.mut[n], unit: '', hist: S.hist, get: v => v[n] } : null;
}
function evoDefaultFile() {
  const f = S.lc.found || [];
  if (S.modelId === 1) return f.find(p => /EvoX Mode23 USA\.xml$/i.test(p)) || f.find(p => /EvoX Mode23/i.test(p)) || '';
  return f.find(p => /MUTII EFI\.xml$/i.test(p)) || f.find(p => /MUTII/i.test(p)) || '';
}
function onLogChannels(msg) {
  const first = !S.lcSeen;
  S.lcSeen = true;
  S.lc = msg;
  if (first && !msg.files.length) {
    const files = S.logFiles && S.logFiles.length ? S.logFiles : [evoDefaultFile()].filter(Boolean);
    if (files.length) { send({ cmd: 'logLoad', files }); return; }
  }
  if (msg.items.length && !S.lcSelSent) {
    S.lcSelSent = true;
    if (!msg.items.some(i => i.on)) {
      const refs = S.logSel || msg.items.filter(i => i.def).map(i => i.ref);
      if (refs.length) { send({ cmd: 'logSelect', refs }); return; }
    }
  }
  if (S.tab === 'logger') renderPage();
}
let evoQueued = false;
function onLogValues(msg) {
  S.lv = msg.v || {}; S.lhz = msg.hz || 0;
  pushEvoHistory(S.lv);
  if (S.tab === 'logger' && !evoQueued) { evoQueued = true; requestAnimationFrame(() => { evoQueued = false; updateLoggerLive(); }); }
}
function setLogFiles(files) {
  files = files.filter(Boolean).filter((f, i, a) => a.indexOf(f) === i);
  S.logFiles = files; store.set('logFiles', files);
  send({ cmd: 'logLoad', files });
}
function setLogSel(refs) {
  S.logSel = refs; store.set('logSel', refs);
  S.lc.items.forEach(i => { i.on = refs.includes(i.ref); });
  send({ cmd: 'logSelect', refs });
}
function evoListHtml() {
  const f = S.lcFilter.trim().toLowerCase();
  const items = S.lc.items.filter(i => !f || (i.name + ' ' + i.ref + ' ' + i.id).toLowerCase().includes(f));
  const lock = S.logger.recording ? ' disabled' : '';
  if (!S.lc.items.length) return '<div class="hint">' + (S.lc.files.length ? 'No MUT channels in these files.' : 'Choose an EvoScan file above.') + '</div>';
  if (!items.length) return '<div class="hint">No channel matches the filter.</div>';
  return items.map(i => {
    const k = 'es:' + i.ref, id = chartId(k);
    const tip = i.name + ' · MUT ' + i.id + (i.addr ? ' → ' + i.addr : '') + (i.eval ? ' · ' + i.eval : '') + (i.notes ? '\n\n' + i.notes : '');
    return '<div class="chan' + (i.ok === false ? ' off' : '') + '" title="' + esc(tip + (i.ok === false ? '\n\nNot readable now: ' + (i.kind === 'mode23' ? 'connect to the ECU.' : 'this ROM\'s MUT table is unknown.') : '')) + '"><label><input type="checkbox" data-es="' + esc(i.ref) + '"' + (i.on ? ' checked' : '') + lock + '>' +
      '<span class="nm">' + esc(i.name) + '</span><span class="mid">' + esc(i.id) + '</span></label>' +
      '<span class="po" id="ev-' + id + '">' + fmtVal(S.lv[i.ref]) + '</span><span class="un">' + esc(i.unit) + '</span>' +
      '<button class="ib cb' + (S.charts.includes(k) ? ' on' : '') + '" data-chart="' + esc(k) + '" title="Chart" aria-label="Chart ' + esc(i.name) + '">' + I_CHART + '</button></div>';
  }).join('');
}
function loggerHtml() {
  const L = S.logger, lc = S.lc;
  const evoOn = lc.items.filter(i => i.on);
  const ready = !!lc.mutTable || (!!lc.evox && S.connected);
  const charts = S.charts.filter(k => chartInfo(k));
  const cards = charts.length
    ? charts.map(k => { const c = chartInfo(k), id = chartId(k); return '<div class="chart"><div class="chart-h"><b>' + esc(c.name) + '</b><span class="cv" id="cv-' + id + '">--</span><span class="cu">' + esc(c.unit) + '</span></div><canvas id="cc-' + id + '"></canvas></div>'; }).join('')
    : '<div class="empty">' + (S.connected ? 'Click the chart button next to a channel to chart it here.' : 'Connect to the ECU to see live values.') + '</div>';
  const how = !S.connected && !L.recording ? 'Connect to the ECU first.'
    : ready && evoOn.length ? 'Logs the ' + evoOn.length + ' ticked EvoScan channel' + (evoOn.length > 1 ? 's' : '') + ' straight from ECU memory over DMA, to a CSV in EvoScan\'s format.'
    : lc.items.length ? (ready ? 'Tick EvoScan channels below. With none ticked, the live RAM values are logged.' : 'The MUT table is not available for this ROM, so the live RAM values are logged.')
    : 'Logs the live RAM values. Load an EvoScan file below to log any MUT channel.';
  const found = (lc.found || []).map(p => opt(p, baseName(p), lc.files[0] === p)).join('');
  const chips = lc.files.map((p, i) => '<span class="fchip" title="' + esc(p) + '">' + esc(baseName(p)) + '<button class="ib" data-rmfile="' + i + '" title="Remove" aria-label="Remove ' + esc(baseName(p)) + '">' + I_X + '</button></span>').join('');
  const lock = L.recording ? ' disabled' : '';
  const table = lc.evox ? (S.connected ? 'Evo X: Mode23 channels are read by address over CAN · ' + evoOn.length + ' of ' + lc.items.length + ' ticked' : 'Evo X: Mode23 channels are read by address once connected.')
    : lc.mutTable ? 'MUT table at 0x' + esc(lc.mutTable) + (lc.direct ? ' · direct reads' : '') + ' · ' + evoOn.length + ' of ' + lc.items.length + ' ticked'
    : S.connected ? 'MUT table not found for this ROM: EvoScan channels cannot be read.' : 'The ROM\'s MUT table is checked when you connect.';
  const ram = mutList();
  return '<div class="side wide">' +
      '<div class="card"><div class="card-h">Recording' + (L.recording ? '<span class="rec">● REC</span>' : '') + '</div>' +
        '<button class="btn ' + (L.recording ? 'stop' : 'go') + ' big wide" id="bRec"' + (S.connected || L.recording ? '' : ' disabled') + '>' + (L.recording ? 'Stop logging' : 'Start logging') + '</button>' +
        '<div class="hint">' + esc(how) + '</div>' +
        '<div class="kv"><span>Time</span><b id="lgTime">' + fmtDur(L.seconds) + '</b></div>' +
        '<div class="kv"><span>Rows</span><b id="lgRows">' + L.rows + '</b></div>' +
        '<div class="kv"><span>Rate</span><b id="lgHz">--</b></div>' +
        (wbExternal() ? '<div class="kv"><span>Wideband</span><b>' + (S.wbv.state === 'running' ? 'logged as WideBandAF' : 'not running') + '</b></div>' : '') +
        '<div class="kv col"><span>File</span><b class="path" id="lgPath">' + esc(L.path || 'Documents\\Evo Live Map\\Logs') + '</b></div>' +
        '<button class="btn" id="bOpenLog"' + (L.path ? '' : ' disabled') + '>Show in folder</button>' +
      '</div>' +
      '<div class="card"><div class="card-h">EvoScan channels</div>' +
        '<label class="f">EvoScan file<select id="selEvo"' + lock + '>' + (found || opt('', 'No EvoScan DataSettings folder found', true)) + (found && !lc.files.length ? opt('', 'Choose a file…', true) : '') + '</select></label>' +
        '<div class="row"><button class="btn" id="bEvoBrowse"' + lock + '>Browse…</button><button class="btn" id="bEvoAdd"' + lock + ' title="Add items from another file, for example your FreeFuel MUT items">Add file…</button></div>' +
        (chips ? '<div class="fchips">' + chips + '</div>' : '') +
        '<div class="hint">' + table + '</div>' +
        (lc.skipped.length ? '<div class="hint">Not read from ECU memory: ' + esc(lc.skipped.slice(0, 6).join(', ')) + (lc.skipped.length > 6 ? ' and ' + (lc.skipped.length - 6) + ' more' : '') + '.</div>' : '') +
        '<div class="row"><input type="search" id="evoFilter" placeholder="Filter channels" value="' + esc(S.lcFilter) + '"><button class="btn sm" id="bEvoDef"' + lock + ' title="Tick the channels EvoScan logs by default">Defaults</button><button class="btn sm" id="bEvoNone"' + lock + '>None</button></div>' +
        '<div class="chans" id="evoList">' + evoListHtml() + '</div>' +
      '</div>' +
      (wbExternal() ? '<div><div class="sect">Wideband</div><div class="chan"><label><span class="nm">AFR · ' + esc(wbLabel()) + '</span></label><span class="po" id="lvWb">' + wbAfrText() + '</span><span class="un">AFR</span><button class="ib cb' + (S.charts.includes('wb:afr') ? ' on' : '') + '" data-chart="wb:afr" title="Chart" aria-label="Chart the wideband">' + I_CHART + '</button></div></div>' : '') +
      '<div><div class="sect">Live RAM values</div>' + (ram.length
        ? ram.map(c => { const k = 'ram:' + c.n; return '<div class="chan"><label><span class="nm">' + esc(c.name) + '</span></label><span class="po" id="lvv-' + c.n + '"></span><span class="un"></span><button class="ib cb' + (S.charts.includes(k) ? ' on' : '') + '" data-chart="' + k + '" title="Chart" aria-label="Chart ' + esc(c.name) + '">' + I_CHART + '</button></div>'; }).join('')
        : '<div class="hint">These come from the definition file once connected.</div>') + '</div>' +
    '</div>' +
    '<div class="work"><div class="charts">' + cards + '</div></div>';
}
function bindEvoList() {
  $$('#evoList [data-es]').forEach(cb => cb.onchange = () => {
    const refs = S.lc.items.filter(i => (i.ref === cb.dataset.es ? cb.checked : i.on)).map(i => i.ref);
    setLogSel(refs);
  });
  $$('#page [data-chart]').forEach(b => b.onclick = () => {
    const k = b.dataset.chart;
    S.charts = S.charts.includes(k) ? S.charts.filter(x => x !== k) : S.charts.concat(k);
    store.set('charts', S.charts); renderPage();
  });
}
function bindLogger() {
  const r = $('#bRec'); if (r) r.onclick = () => send({ cmd: S.logger.recording ? 'loggerStop' : 'loggerStart' });
  const o = $('#bOpenLog'); if (o) o.onclick = () => invoke('open_path', { path: S.logger.path }).catch(e => addLog('warn', 'Could not open the folder: ' + e));
  const pick = () => invoke('pick_open', { title: 'Choose an EvoScan data file', filter: 'EvoScan files', exts: ['xml'], start: dirName(S.lc.files[0] || S.lc.found[0] || '') }).catch(e => { addLog('warn', String(e)); return null; });
  const sel = $('#selEvo'); if (sel) sel.onchange = () => { if (sel.value) setLogFiles([sel.value].concat(S.lc.files.slice(1))); };
  const br = $('#bEvoBrowse'); if (br) br.onclick = async () => { const p = await pick(); if (p) setLogFiles([p].concat(S.lc.files.slice(1))); };
  const ad = $('#bEvoAdd'); if (ad) ad.onclick = async () => { const p = await pick(); if (p) setLogFiles(S.lc.files.concat(p)); };
  $$('#page [data-rmfile]').forEach(b => b.onclick = () => { const i = +b.dataset.rmfile; setLogFiles(S.lc.files.filter((f, j) => j !== i)); });
  const d = $('#bEvoDef'); if (d) d.onclick = () => { setLogSel(S.lc.items.filter(i => i.def).map(i => i.ref)); renderPage(); };
  const n = $('#bEvoNone'); if (n) n.onclick = () => { setLogSel([]); renderPage(); };
  const f = $('#evoFilter'); if (f) f.oninput = () => { S.lcFilter = f.value; $('#evoList').innerHTML = evoListHtml(); bindEvoList(); };
  bindEvoList();
  updateLoggerLive();
}
function updateLoggerLive() {
  const L = S.logger;
  const tEl = $('#lgTime'); if (tEl) tEl.textContent = fmtDur(L.seconds);
  const rEl = $('#lgRows'); if (rEl) rEl.textContent = L.rows;
  const hz = L.recording && L.mode === 'evoscan' ? (L.hz || S.lhz) : S.lhz;
  const hEl = $('#lgHz'); if (hEl) hEl.textContent = hz ? hz.toFixed(1) + ' samples/s' : (L.recording && L.mode === 'ram' ? 'live RAM rate' : '--');
  for (const i of S.lc.items) { const e = document.getElementById('ev-' + chartId('es:' + i.ref)); if (e) e.textContent = fmtVal(S.lv[i.ref]); }
  const v = S.live;
  for (const c of mutList()) { const e = document.getElementById('lvv-' + c.n); if (e && c.n < v.length) e.textContent = fmtLive(v[c.n]); }
  drawCharts();
}
function drawCharts() {
  const now = performance.now() / 1000, span = 60;
  for (const k of S.charts) {
    const info = chartInfo(k); if (!info) continue;
    const id = chartId(k);
    const cv = document.getElementById('cc-' + id); if (!cv) continue;
    const val = document.getElementById('cv-' + id);
    const dpr = window.devicePixelRatio || 1, w = cv.clientWidth, h = cv.clientHeight;
    if (!w || !h) continue;
    if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(h * dpr)) { cv.width = Math.round(w * dpr); cv.height = Math.round(h * dpr); }
    const g = cv.getContext('2d');
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    g.clearRect(0, 0, w, h);
    g.strokeStyle = '#262D38'; g.lineWidth = 1;
    for (let i = 1; i < 4; i++) { const y = Math.round(h * i / 4) + 0.5; g.beginPath(); g.moveTo(0, y); g.lineTo(w, y); g.stroke(); }
    const pts = info.hist.filter(p => now - p.t <= span && isFinite(info.get(p.v)));
    if (!pts.length) { if (val) val.textContent = '--'; continue; }
    let lo = Infinity, hi = -Infinity;
    for (const p of pts) { const x = info.get(p.v); if (x < lo) lo = x; if (x > hi) hi = x; }
    const rlo = lo, rhi = hi;
    if (hi - lo < 1e-6) { hi += 1; lo -= 1; }
    const pad = (hi - lo) * 0.1; lo -= pad; hi += pad;
    g.strokeStyle = '#F5A524'; g.lineWidth = 1.5; g.beginPath();
    pts.forEach((p, i) => { const x = w - (now - p.t) / span * w, y = h - (info.get(p.v) - lo) / (hi - lo) * h; if (i) g.lineTo(x, y); else g.moveTo(x, y); });
    g.stroke();
    g.fillStyle = '#9AA4B2'; g.font = '11px Consolas, monospace';
    g.fillText('max ' + fmtLive(rhi), 6, 14); g.fillText('min ' + fmtLive(rlo), 6, h - 6);
    if (val) val.textContent = fmtLive(info.get(pts[pts.length - 1].v));
  }
}

// ------------------------------------------------------------------ patcher

const PATCH_HELP = '<div class="card help-card"><div class="card-h">How patches work</div>' +
  '<p>A patch swaps a run of bytes in the ROM <b>file</b> between two known versions: the original bytes and the patched bytes. Nothing is sent to the car: flash the saved .bin with ECUFlash afterwards.</p>' +
  '<div class="sect">In the definition XML</div>' +
  '<p>Each patch is two parts: a <code>bloblist</code> scaling holding both versions, and a table saying where they go. It can be its own small XML, or part of a full ECUFlash definition (only bloblist tables appear here).</p>' +
  '<pre class="code">' + esc('<scaling name="MyPatch" storagetype="bloblist">\n  <data name="Original" value="2F86 6F22 7FFC"/>\n  <data name="Patched"  value="D001 402B 0009"/>\n</scaling>\n\n<table name="My patch" category="Patches"\n       address="4C000" scaling="MyPatch"/>') + '</pre>' +
  '<ul class="tight">' +
    '<li><code>address</code> is the offset in the ROM file, in hex without 0x (as in ECUFlash).</li>' +
    '<li><code>Original</code> and <code>Patched</code> are hex bytes, the same length. Spaces are ignored.</li>' +
    '<li>The table\'s <code>scaling</code> must match the scaling\'s <code>name</code>.</li>' +
    '<li><code>category</code> groups patches in the list.</li>' +
    '<li>ECUFlash-style names work too: <code>Stock</code>/<code>Patched</code>, <code>Off</code>/<code>On</code>, <code>Disabled</code>/<code>Enabled</code>.</li>' +
  '</ul>' +
  '<div class="sect">Example: a one-byte switch</div>' +
  '<pre class="code">' + esc('<scaling name="OffOn" storagetype="bloblist">\n  <data name="Off" value="00"/>\n  <data name="On"  value="01"/>\n</scaling>\n<table name="Feature enable" category="Options"\n       address="3F0B0" scaling="OffOn"/>') + '</pre>' +
  '<div class="hint">Example addresses and bytes only. Use the ones from the patch author.</div>' +
  '<div class="sect">What the status means</div>' +
  '<ul class="tight">' +
    '<li><b>Not patched</b>: the ROM has the original bytes. Apply is safe.</li>' +
    '<li><b>Patched</b>: the ROM already has the patched bytes. Undo restores the originals.</li>' +
    '<li><b>Matches neither</b>: something else is there: a different ROM version, or another patch got there first. Check before using Apply anyway.</li>' +
    '<li><b>Outside this ROM</b>: the address is past the end of the file, usually the wrong XML for this ROM.</li>' +
  '</ul></div>';
const PSTATUS = { patched: ['Patched', 'ok'], original: ['Not patched', ''], mismatch: ['Matches neither', 'bad'], outside: ['Outside this ROM', 'bad'], noRom: ['Open a ROM', ''] };
function baseName(p) { return String(p || '').split(/[\\/]/).pop(); }
function dirName(p) { const s = String(p || ''); const i = Math.max(s.lastIndexOf('\\'), s.lastIndexOf('/')); return i > 0 ? s.slice(0, i) : ''; }
function patcherHtml() {
  const P = S.patcher, sel = P.patches.find(p => p.name === S.patchSel);
  const cats = {};
  P.patches.forEach(p => { const c = p.category || 'Patches'; (cats[c] = cats[c] || []).push(p); });
  const rows = P.patches.length
    ? Object.entries(cats).map(([c, list]) => '<tr class="pcat"><td colspan="3">' + esc(c) + '</td></tr>' + list.map(p => {
        const st = PSTATUS[p.status] || [p.status, ''];
        const armed = S.forceArm === p.name;
        const act = p.status === 'patched' ? '<button class="btn sm" data-undo="' + esc(p.name) + '">Undo</button>'
          : p.status === 'original' ? '<button class="btn sm go" data-apply="' + esc(p.name) + '">Apply</button>'
          : p.status === 'mismatch' ? '<button class="btn sm' + (armed ? ' warn' : '') + '" data-force="' + esc(p.name) + '">' + (armed ? 'Click again to apply anyway' : 'Apply anyway…') + '</button>' : '';
        return '<tr class="prow' + (S.patchSel === p.name ? ' on' : '') + '" data-psel="' + esc(p.name) + '"><td>' + esc(p.name) + '<div class="hint mono">0x' + esc(p.addr) + ' · ' + p.len + ' bytes</div></td><td><span class="badge ' + st[1] + '">' + st[0] + '</span></td><td class="act">' + act + '</td></tr>';
      }).join('')).join('')
    : '<tr><td colspan="3" class="hint">' + (P.xml ? 'No patches in this definition file.' : 'Choose a definition file with patches (bloblist tables).') + '</td></tr>';
  const detail = sel
    ? '<div class="card"><div class="card-h">' + esc(sel.name) + '</div>' +
        '<div class="kv"><span>Address</span><b>0x' + esc(sel.addr) + '</b></div><div class="kv"><span>Length</span><b>' + sel.len + ' bytes</b></div>' +
        '<div class="sect">Original bytes</div><div class="hex">' + esc(sel.original || '—') + '</div>' +
        '<div class="sect">Patched bytes</div><div class="hex">' + esc(sel.patched || '—') + '</div>' +
        '<div class="sect">In this ROM now</div><div class="hex">' + esc(sel.current || '—') + '</div></div>'
    : '<div class="card"><div class="hint">Select a patch to see its bytes.</div></div>';
  return '<div class="setup"><div class="setup-inner">' +
    '<div class="col-main">' +
      '<h1>Patcher</h1><p class="lead">Apply or undo the patches in a definition file on a ROM file (.bin). Nothing is written to the ECU here: flash the saved ROM with ECUFlash.</p>' +
      '<div class="card"><div class="card-h"><span class="num">1</span>Files</div>' +
        '<div class="filerow"><span class="lbl">Definition (XML)</span><span class="fpath" title="' + esc(P.xml) + '">' + esc(baseName(P.xml) || 'None chosen') + '</span><button class="btn" id="bPXml">Choose…</button></div>' +
        '<div class="filerow"><span class="lbl">ROM file</span><span class="fpath" title="' + esc(P.rom) + '">' + esc(P.rom ? baseName(P.rom) + ' (' + P.romSize + ' bytes)' : 'None chosen') + '</span><button class="btn" id="bPRom">Choose…</button></div>' +
      '</div>' +
      '<div class="card"><div class="card-h"><span class="num">2</span>Patches <small>' + P.patches.length + '</small></div><table class="ptable">' + rows + '</table></div>' +
      '<div class="card"><div class="card-h"><span class="num">3</span>Save' + (P.dirty ? '<span class="bad">Unsaved changes</span>' : (P.rom ? '<span class="ok">No unsaved changes</span>' : '')) + '</div>' +
        '<div class="row">' +
          '<button class="btn go" id="bPSaveAs"' + (P.rom ? '' : ' disabled') + '>Save as…</button>' +
          '<button class="btn' + (S.overwriteArm ? ' warn' : '') + '" id="bPSave"' + (P.dirty ? '' : ' disabled') + '>' + (S.overwriteArm ? 'Click again to overwrite' : 'Save over the original') + '</button>' +
          '<button class="btn" id="bPRevert"' + (P.dirty ? '' : ' disabled') + '>Discard changes</button>' +
        '</div><div class="hint">Save as… keeps your original ROM file untouched.</div></div>' +
    '</div>' +
    '<div class="col-side">' + detail + PATCH_HELP + '</div>' +
  '</div></div>';
}
function bindPatcher() {
  const P = S.patcher;
  const on = (id, f) => { const e = document.getElementById(id); if (e) e.onclick = f; };
  const pick = (cmd, args) => invoke(cmd, args).catch(e => { addLog('warn', String(e)); return null; });
  on('bPXml', async () => { const p = await pick('pick_open', { title: 'Choose a definition file', filter: 'Definition files', exts: ['xml'], start: 'xml' }); if (p) send({ cmd: 'patcherLoad', xml: p }); });
  on('bPRom', async () => { const p = await pick('pick_open', { title: 'Choose a ROM file', filter: 'ROM files', exts: ['bin', 'hex'], start: dirName(P.rom) }); if (p) send({ cmd: 'patcherLoad', rom: p }); });
  on('bPSaveAs', async () => {
    const name = baseName(P.rom).replace(/\.bin$/i, '') + '_patched.bin';
    const p = await pick('pick_save', { title: 'Save the patched ROM', filter: 'ROM files', exts: ['bin'], name, dir: dirName(P.rom) });
    if (p) send({ cmd: 'patcherSave', path: p });
  });
  on('bPSave', () => {
    if (!S.overwriteArm) {
      S.overwriteArm = true; renderPage();
      setTimeout(() => { if (S.overwriteArm) { S.overwriteArm = false; if (S.tab === 'patcher') renderPage(); } }, 3000);
      return;
    }
    S.overwriteArm = false; send({ cmd: 'patcherSave' });
  });
  on('bPRevert', () => send({ cmd: 'patcherRevert' }));
  $$('#page [data-apply]').forEach(b => b.onclick = e => { e.stopPropagation(); send({ cmd: 'patcherApply', names: [b.dataset.apply] }); });
  $$('#page [data-undo]').forEach(b => b.onclick = e => { e.stopPropagation(); send({ cmd: 'patcherUndo', names: [b.dataset.undo] }); });
  $$('#page [data-force]').forEach(b => b.onclick = e => {
    e.stopPropagation();
    const n = b.dataset.force;
    if (S.forceArm !== n) { S.forceArm = n; renderPage(); return; }
    S.forceArm = null; send({ cmd: 'patcherApply', names: [n], force: true });
  });
  $$('#page [data-psel]').forEach(tr => tr.onclick = () => { S.patchSel = tr.dataset.psel; renderPage(); });
}

// ------------------------------------------------------------------ start

async function main() {
  if (POPOUT) {
    document.body.classList.add('pop');
    await listen('core', e => onCore(e.payload));
    await listen('maps-snapshot', e => { applySnapshot(e.payload); renderPopout(); });
    renderPopout();
    await emitEv('popout-ready', { index: window.__MAP_INDEX__ });
    return;
  }
  renderBar(); renderTabs(); renderPage();
  addLog('info', 'Starting the livemap engine…');
  await listen('core', e => onCore(e.payload));
  await listen('popout-ready', () => { emitEv('maps-snapshot', snapshot()); });
  await listen('popout-closed', e => { S.popped.delete(Number(e.payload)); if (S.tab === 'live') renderPage(); });
  try { await invoke('core_start'); }
  catch (err) { addLog('warn', 'Could not start livemap-core: ' + err); }
}
main();
