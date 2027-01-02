import { Adapter, MODE, TIMER, MOUSE_EXTRAS, HAPTICS, decode, encode, check, defaults } from './device.js';
import { Updater, askUpdater, knownUpdater, sha256, soon } from './updater.js';

export const APP_VERSION = '1.6.0';
const $ = s => document.querySelector(s), main = $('#main'), sheet = $('#sheet');
const store = { get(k) { try { return localStorage.getItem(k); } catch { return null; } }, set(k, v) { try { localStorage.setItem(k, v); } catch {} } };
const clone = o => JSON.parse(JSON.stringify(o)), same = (a, b) => JSON.stringify(a) === JSON.stringify(b);

// ---- vocabulary ----
const SRC = ['A', 'B', 'X', 'Y', 'LB', 'RB', 'LT', 'RT', 'Left stick', 'Right stick', 'Left menu', 'Right menu', 'Steam', 'Quick (…)',
  'Up', 'Down', 'Left', 'Right', 'L4', 'R4', 'L5', 'R5', 'Left pad', 'Right pad', 'Left grip', 'Right grip'];
const SRC_LONG = { 8: 'Left stick press', 9: 'Right stick press', 10: 'Left menu button', 11: 'Right menu button', 12: 'Steam button', 13: 'Quick access button',
  14: 'D-pad up', 15: 'D-pad down', 16: 'D-pad left', 17: 'D-pad right', 18: 'L4, upper left back button', 19: 'R4, upper right back button',
  20: 'L5, lower left back button', 21: 'R5, lower right back button', 22: 'Left pad press', 23: 'Right pad press', 24: 'Left grip touch', 25: 'Right grip touch' };
const OUT = [
  ['Off', 'A', 'B', 'X', 'Y', 'LB', 'RB', 'LT', 'RT', 'View', 'Menu', 'L3', 'R3', 'Xbox', 'Not used', 'Up', 'Down', 'Left', 'Right'],
  ['Off', 'B', 'A', 'Y', 'X', 'L', 'R', 'ZL', 'ZR', '−', '+', 'L3', 'R3', 'Home', 'Capture', 'Up', 'Down', 'Left', 'Right'],
  ['Off', 'Cross', 'Circle', 'Square', 'Triangle', 'L1', 'R1', 'L2', 'R2', 'Create', 'Options', 'L3', 'R3', 'PS', 'Touchpad', 'Up', 'Down', 'Left', 'Right']];
const SHAPES = { 1: '✕', 2: '○', 3: '□', 4: '△' };  // the full names don't fit on a key
const OUT_GROUPS = [['Face buttons', [1, 2, 3, 4]], ['Shoulders', [5, 6, 7, 8]], ['D-pad', [15, 16, 17, 18]], ['Sticks and system', [11, 12, 9, 10, 13, 14]], ['', [0]]];
const PADS = ['Off', 'Left stick', 'Right stick', 'D-pad', 'The whole touchpad', 'Its half of the touchpad'];
const NAMES = ['PC as Xbox', 'Switch 2', 'PC as PS5'], SEES = ['your PC', 'the Switch', 'your PC'];
const INV = { pitch: 1, yaw: 2, roll: 4, ly: 8, ry: 16 };

// ---- state ----
let dev = null, demo = false, saved = null, cur = null, profile = +(store.get('profile') ?? 1), view = 'buttons', live = null, bundled = null, busy = false;
const dirty = () => !!cur && !same(cur, saved);

function toast(t) { const e = document.createElement('span'); e.textContent = t; $('#toast').replaceChildren(e); clearTimeout(toast.t); toast.t = setTimeout(() => $('#toast').replaceChildren(), 3500); }
const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
const explain = e => e?.name === 'SecurityError' ? 'Chrome blocked access to the adapter. Unplug it, plug it in again and allow access when asked.'
  : e?.name === 'NetworkError' || e?.name === 'InvalidStateError' ? 'The connection to the adapter dropped. Check the cable, then connect again.' : (e?.message || 'Something went wrong.');

// ---- screens ----
function render() {
  document.body.dataset.profile = cur ? profile : '';
  const on = !!cur;
  $('#nav').hidden = !on;
  $('#savebar').hidden = !on || !dirty() || demo;
  $('#status').className = dev ? 'on' : '';
  $('#status span').textContent = dev ? 'Connected' : demo ? 'Preview only' : 'Not connected';
  if (!on) return renderStart();
  $('#nav').innerHTML = [['buttons', 'Buttons'], ['sticks', 'Sticks'], ['motion', 'Motion'], ['adapter', 'Adapter']]
    .map(([k, t]) => `<button type="button" data-view="${k}" ${view === k ? 'aria-current="page"' : ''}>${t}</button>`).join('');
  ({ buttons: renderButtons, sticks: renderSticks, motion: renderMotion, adapter: renderAdapter })[view]();
  paintLive();
}

function renderStart() {
  if (dev) return void (main.innerHTML = `<h2>Update the adapter first</h2>
  <p>It has firmware ${esc(dev.info.firmware)}, and this version of the app needs ${esc(bundled.version)}. Your settings stay on the adapter.</p>
  <div class="actions"><button type="button" class="go wide" id="update">Update adapter</button></div>`);
  const ok = 'usb' in navigator;
  main.innerHTML = `
  <h2>Connect the adapter</h2>
  ${ok ? '' : `<p class="error">This browser can't talk to USB devices. Open this page in Chrome on Android, or Chrome or Edge on a computer.</p>`}
  <ol>
    <li>On the controller, hold <b>all four back buttons and D-pad up</b> for a second. The adapter's light turns blue-green.</li>
    <li>Unplug the adapter from your Switch 2 or PC and plug it into this phone.</li>
    <li>Tap Connect and choose <b>Controller Adapter Setup</b>.</li>
  </ol>
  <div class="actions">
    <button class="go wide" id="connect" type="button" ${ok ? '' : 'disabled'}>Connect</button>
    <button class="wide" id="preview" type="button">Look around without the adapter</button>
  </div>
  <p id="err" class="error" role="alert"></p>
  <p class="soft small">No blue-green light? Press the BOOT button on the adapter three times quickly instead.</p>
  <h2>First install or repair</h2>
  <p>If the adapter has older firmware, or stopped working, install the current version from here. ${WINDOWS ? 'Tap the button for the steps.' : 'Hold BOOT on the adapter while you plug it into this phone, then tap the button.'}</p>
  <div class="actions"><button class="wide" id="repair" type="button" ${ok ? '' : 'disabled'}>Install firmware</button></div>`;
}

const tabs = () => `<div class="tabs" role="group" aria-label="Settings for">${[1, 0, 2].map(i => `<button type="button" data-profile="${i}" aria-pressed="${profile === i}">${NAMES[i]}</button>`).join('')}</div>`;
const P = () => cur.p[profile];
function key(i) {
  const o = P().map[i], d = defaults().p[profile].map[i], padUse = (i === 22 && P().lpadMode === 3) || (i === 23 && P().rpadMode === 3);
  const face = padUse ? 'D-pad' : (profile === 2 && SHAPES[o]) || OUT[profile][o];
  return `<button type="button" class="key ${o !== d ? 'changed' : ''} ${o === 0 && !padUse ? 'off' : ''}" data-key="${i}" aria-label="${esc(SRC_LONG[i] || SRC[i])} acts as ${esc(padUse ? 'D-pad' : OUT[profile][o])}">
    <small>${esc(SRC[i])}</small><b${face.length > 3 ? ' class="long"' : ''}>${esc(face)}</b></button>`;
}
const keys = (...a) => a.map(key).join('');
function renderButtons() {
  const letters = profile === 1 && P().map[0] === 2 && P().map[1] === 1 && P().map[2] === 4 && P().map[3] === 3;
  main.innerHTML = `${tabs()}
  <p>Small text is the button on your controller. Large text is what ${SEES[profile]} sees. Tap one to change it${dev ? ', or press it on the controller to find it' : ''}.</p>
  <div class="sheet">
    <div class="row"><div class="half two">${keys(6, 4)}</div><div class="half two">${keys(5, 7)}</div></div>
    <div class="row"><div class="half cross">${keys(14, 16, 17, 15)}</div><div class="half cross">${keys(3, 2, 1, 0)}</div></div>
    <div class="row"><div class="half two">${keys(10, 12)}</div><div class="half two">${keys(13, 11)}</div></div>
    <div class="row"><div class="half two">${keys(8, 22)}</div><div class="half two">${keys(23, 9)}</div></div>
    <div><p class="group">On the back</p><div class="row"><div class="half three">${keys(24, 18, 20)}</div><div class="half three">${keys(21, 19, 25)}</div></div></div>
  </div>
  ${profile === 1 ? `<label class="check"><input type="checkbox" id="letters" ${letters ? 'checked' : ''}><span>Match the printed letters, so A is A and X is X</span></label>
  <p class="soft small">Off, buttons match by position, like a Nintendo controller: the bottom one is B.</p>` : ''}
  <div class="actions"><button type="button" id="resetmap">Reset these buttons</button></div>`;
}

const slider = (k, t, min, max, unit, help = '', step = 1, extra = '') => `<div class="setting"><div class="top"><label for="${k}"><b>${t}</b></label><output id="o-${k}">${P()[k]}${unit}</output></div>
  ${help ? `<p class="soft small" style="margin:0">${help}</p>` : ''}<input type="range" id="${k}" data-num="${k}" data-unit="${unit}" min="${min}" max="${max}" step="${step}" value="${P()[k]}">${extra}</div>`;
const flag = (bit, t) => `<label class="check"><input type="checkbox" data-inv="${bit}" ${P().invert & bit ? 'checked' : ''}><span>${t}</span></label>`;
const pick = (k, t) => `<div class="setting"><label for="${k}"><b>${t}</b></label><select id="${k}" data-num="${k}">${PADS.map((n, i) => i > 3 && profile !== 2 ? '' : `<option value="${i}" ${P()[k] === i ? 'selected' : ''}>${n}</option>`).join('')}</select></div>`;
function renderSticks() {
  const pad = (s, S) => pick(s + 'padMode', `${S} pad works as`) + ([1, 2].includes(P()[s + 'padMode']) ? slider(s + 'padSens', `${S} pad speed`, 10, 200, '%', 'Higher needs a shorter slide.', 5) : '');
  main.innerHTML = `${tabs()}
  <h2>Sticks</h2>
  ${slider('lDead', 'Left stick deadzone', 0, 50, '%', 'Raise this if you drift with the stick at rest.')}
  ${slider('rDead', 'Right stick deadzone', 0, 50, '%')}
  ${flag(INV.ly, 'Flip left stick up and down')}${flag(INV.ry, 'Flip right stick up and down')}
  <h2>Trackpads</h2>${pad('l', 'Left')}${pad('r', 'Right')}
  <p class="soft small">As a D-pad, press near an edge. As a stick, slide from wherever your thumb lands.${profile === 2 ? ' As half of the touchpad, the left pad is its left side and the right pad is its right side.' : ''}</p>
  <h2>Triggers and rumble</h2>
  ${slider('trigger', 'Trigger press point', 1, 100, '%', profile === 1 ? 'How far to pull before ZL or ZR counts.' : 'Only used for a trigger set to act as a normal button.')}
  ${slider('rumble', 'Rumble strength', 0, 200, '%', '', 5)}
  <div class="actions"><button type="button" id="buzz" ${dev ? '' : 'disabled'}>Test rumble</button></div>`;
}
function renderMotion() {
  main.innerHTML = `${tabs()}${profile === 0
    ? `<h2>Xbox controllers have no motion</h2><p>Choose Switch 2 or PC as PS5 above to adjust motion.</p>`
    : `<p>If the camera moves too far when you turn the controller, lower the matching speed. If it moves the wrong way, reverse it.</p>
    ${slider('gyroYaw', 'Turning left and right', 0, 250, '%', '', 5, flag(INV.yaw, 'Reverse left and right'))}
    ${slider('gyroPitch', 'Tilting up and down', 0, 250, '%', '', 5, flag(INV.pitch, 'Reverse up and down'))}
    ${slider('gyroRoll', 'Rolling side to side', 0, 250, '%', 'Used for steering in racing games.', 5, flag(INV.roll, 'Reverse rolling'))}
    <h2>Check the sensor</h2><p class="soft">${dev ? 'Move the controller. All three should settle near zero when it is still.' : 'Connect the adapter to see live readings.'}</p>
    <div id="gyro">${['Turn', 'Tilt', 'Roll'].map(t => `<div class="meter"><span>${t}</span><div><i></i></div><span>0°/s</span></div>`).join('')}</div>`}`;
}
function renderAdapter() {
  const fw = dev?.info.firmware, newer = fw && bundled && cmp(bundled.version, fw) > 0;
  main.innerHTML = `
  <h2>Finish and play</h2>
  <p>Saves your changes and sets which system the adapter is ready for. Then unplug it from this phone and plug it in there.</p>
  <div class="actions">${[[MODE.SWITCH, 'Use with Switch 2'], [MODE.XBOX, 'Use with PC as Xbox'], [MODE.PS5, 'Use with PC as PS5'], [MODE.STEAM, 'Use with Steam'], [MODE.MOUSE, 'Use as a mouse']].filter(([m]) => !dev || dev.can(m)).map(([m, t]) => `<button type="button" class="go" data-leave="${m}" ${dev ? '' : 'disabled'}>${t}</button>`).join('')}</div>
  <p class="soft small">While playing, hold all four back buttons with Y for Switch 2, X for Xbox, B for PS5, A for Steam, D-pad down for mouse, or D-pad up for this setup.</p>
  <p class="soft small">Pick PS5 for PC games that support a PS5 controller, and Xbox for the rest. If you launch a game through Steam, turn off Steam Input for it so the game sees the PS5 controller itself.</p>
  <p class="soft small">Use with Steam passes your controller through untouched. Steam's own settings apply there, not the ones in this app.</p>
  <div class="setting"><label for="start"><b>When it gets power, start as</b></label><select id="start">${['Whatever was used last', 'PC as Xbox', 'Switch 2', 'PC as PS5', 'Steam', 'Mouse'].map((t, i) => i > 3 && dev && !dev.can(i === 4 ? MODE.STEAM : MODE.MOUSE) ? '' : `<option value="${i}" ${cur.startMode === i ? 'selected' : ''}>${t}</option>`).join('')}</select></div>
  ${dev && !dev.can(TIMER) ? '' : `<div class="setting"><label for="idle"><b>Turn the controller off after</b></label><select id="idle">${[...new Set([0, 5, 10, 15, 30, 60, cur.idleOff])].sort((a, b) => a - b).map(n => `<option value="${n}" ${cur.idleOff === n ? 'selected' : ''}>${n ? `${n} minutes without use` : 'Never'}</option>`).join('')}</select>
  <p class="soft small">Saves battery in every mode. Pressing, touching or moving the controller restarts the timer. Not used while it is plugged in by cable.</p></div>`}
  ${dev && !dev.can(HAPTICS) ? '' : `<div class="setting"><label for="padHaptics"><b>Trackpad feedback</b></label><select id="padHaptics">${[[1, 'Off'], [2, 'Light'], [0, 'Medium'], [3, 'Strong']].map(([v, t]) => `<option value="${v}" ${cur.padHaptics === v ? 'selected' : ''}>${t}</option>`).join('')}</select>
  <p class="soft small">In games, a click when you press a trackpad. As a mouse, small ticks while you slide or scroll. Steam uses its own.</p></div>`}
  ${dev && !dev.can(MODE.MOUSE) ? '' : `<h2>Mouse</h2>
  <table class="keys"><tbody>${[['Right trackpad', 'Move the pointer'], ['Left trackpad', 'Scroll'], ['Right trigger', 'Left click'], ['Left trigger', 'Right click'],
    ...(dev && !dev.can(MOUSE_EXTRAS) ? [] : [['B', 'Back'], ['Left stick up, down', 'Volume'], ['D-pad left, right', dev && !dev.can(HAPTICS) ? 'Skip in a video' : 'Scrub through a video']]), ...(dev && !dev.can(HAPTICS) ? [] : [['D-pad up, down', 'Play or pause']])].map(([a, b]) => `<tr><th scope="row">${a}</th><td>${b}</td></tr>`).join('')}</tbody></table>
  ${dev && !dev.can(MOUSE_EXTRAS) ? '' : `<div class="setting"><label for="mouseStick"><b>Right stick</b></label><select id="mouseStick">${['Move the pointer slowly', 'Scroll', 'Arrow keys', 'Nothing'].map((t, i) => `<option value="${i}" ${cur.mouseStick === i ? 'selected' : ''}>${t}</option>`).join('')}</select></div>`}
  ${[['mouseSpeed', 'Pointer speed'], ['scrollSpeed', 'Scroll speed']].map(([k, t]) => `<div class="setting"><div class="top"><label for="${k}"><b>${t}</b></label><output id="o-${k}">${cur[k]}%</output></div>
  <input type="range" id="${k}" data-all="${k}" min="10" max="250" step="5" value="${cur[k]}"></div>`).join('')}
  <label class="check"><input type="checkbox" id="scrollFlip" ${cur.scrollFlip ? 'checked' : ''}><span>Reverse scrolling, so the page follows your thumb</span></label>`}
  <h2>Updates</h2>
  <p id="fwline">${fw ? `The adapter has firmware ${esc(fw)}. ` : ''}${newer ? `<b>Version ${esc(bundled.version)} is ready to install.</b>` : fw && bundled ? 'That is the newest version this app has.' : ''}</p>
  <div class="actions"><button type="button" id="update" ${dev && bundled ? '' : 'disabled'} class="${newer ? 'go' : ''}">${newer ? 'Update adapter' : 'Reinstall firmware'}</button>
  <button type="button" id="check">Check for updates</button></div>
  <p class="soft small" id="offline"></p>
  <h2>Backup</h2>
  <div class="actions pair"><button type="button" id="export">Save a backup</button><button type="button" id="import">Load a backup</button></div>
  <input type="file" id="file" accept=".json,application/json" hidden>
  <div class="actions"><button type="button" id="factory">Reset all settings</button></div>
  <p class="soft small">App ${APP_VERSION}. <a href="https://github.com/GainzGoblin69/steam-controller-adapter">Source code and licenses</a></p>`;
  offlineReady().then(r => { const e = $('#offline'); if (e) e.textContent = r ? 'This app is saved on this device and works without internet.' : 'Not saved for offline use yet. Open the app once with internet.'; });
}

// ---- live view ----
function paintLive() {
  if (!live) return;
  document.querySelectorAll('[data-key]').forEach(k => k.classList.toggle('down', !!(live.pressed >>> +k.dataset.key & 1)));
  const g = $('#gyro');
  if (g) [live.gyro[1], live.gyro[0], live.gyro[2]].forEach((v, i) => {
    const m = g.children[i], bar = m.querySelector('i'), w = Math.min(50, Math.abs(v) / 6);
    bar.style.width = w + '%'; bar.style.left = (v < 0 ? 50 - w : 50) + '%'; m.lastElementChild.textContent = Math.round(v) + '°/s';
  });
  if (dev) $('#status span').textContent = live.connected ? `Connected${live.battery ? `, ${live.battery}%` : ''}` : 'Controller is off';
}
let quiet = 0;
async function poll(d) {
  let fails = 0;
  while (dev === d) {
    if (!busy && !document.hidden) {
      try {
        const was = live?.pressed || 0; live = await d.live(); fails = 0;
        // Bring a newly pressed button into view.
        const fresh = live.pressed & ~was;
        if (fresh && view === 'buttons' && !sheet.open) { const e = $(`[data-key="${31 - Math.clz32(fresh)}"]`); e?.scrollIntoView({ block: 'nearest', behavior: matchMedia('(prefers-reduced-motion:reduce)').matches ? 'auto' : 'smooth' }); }
        paintLive();
      } catch { if (++fails > 5) return lost(d); }
    }
    await new Promise(r => setTimeout(r, 40));
  }
}

// ---- connection ----
async function connect(a) {
  try {
    await a.open();
    if (a.outdated && bundled) { dev = a; demo = false; cur = saved = live = null; return render(); }
    if (!a.compatible) { await a.close(); throw new Error('This adapter has firmware for a different version of the app. Use Install firmware below to match them.'); }
    saved = await a.read(); cur = clone(saved); dev = a; demo = false; live = null;
    render(); poll(a);
    if (bundled && cmp(bundled.version, a.info.firmware) > 0) toast(`Firmware ${bundled.version} is available under Adapter`);
  } catch (e) {
    if (e?.name === 'NotFoundError') return;
    render(); const el = $('#err'); if (el) el.textContent = explain(e);
  }
}
function lost(d) {
  if (dev !== d) return;
  dev = null; live = null;
  if (busy) return;
  if (dirty()) { demo = true; render(); toast('Adapter unplugged. Your unsaved changes are kept here until you reconnect.'); keep = cur; }
  else { cur = saved = null; render(); }
}
let keep = null;
async function reconnect(a) {
  const mine = keep; keep = null;
  await connect(a);
  if (dev && mine) { cur = mine; render(); }
}

async function saveNow() {
  if (!dev || !dirty()) return true;
  busy = true;
  try { await dev.save(cur); saved = clone(cur); toast('Saved to the adapter'); return true; }
  catch (e) { toast(explain(e)); return false; }
  finally { busy = false; render(); }
}

// ---- editing ----
function edit(f) { f(P(), cur); const y = scrollY; render(); scrollTo(0, y); }
function chooseOutput(i) {
  const now = P().map[i], pad = i === 22 ? P().lpadMode : i === 23 ? P().rpadMode : 0;
  sheet.innerHTML = `<h2 style="margin-top:0">${esc(SRC_LONG[i] || SRC[i])}</h2>
   ${pad === 3 ? '<p>This pad works as a D-pad at its edges. This choice is for pressing its centre.</p>' : i > 23 ? '<p>This one reacts to touch, without pressing.</p>' : ''}
   ${OUT_GROUPS.map(([t, l]) => `${t ? `<h3>${t}</h3>` : ''}<div class="choices">${l.filter(o => !(profile === 0 && o === 14)).map(o => `<button type="button" data-out="${o}" aria-pressed="${o === now}">${esc(OUT[profile][o])}</button>`).join('')}</div>`).join('')}
   <button type="button" class="wide" data-close>Cancel</button>`;
  sheet.onclick = e => { const o = e.target.closest('[data-out]'); if (o) { edit(p => p.map[i] = +o.dataset.out); sheet.close(); } else if (e.target.closest('[data-close]') || e.target === sheet) sheet.close(); };
  sheet.showModal();
}
function ask(title, text, yes) {
  return new Promise(res => {
    sheet.innerHTML = `<h2 style="margin-top:0">${title}</h2><p>${text}</p><div class="actions pair"><button type="button" data-no>Cancel</button><button type="button" class="go" data-yes>${yes}</button></div>`;
    let r = false; sheet.onclick = e => { if (e.target.closest('[data-yes]')) { r = true; sheet.close(); } else if (e.target.closest('[data-no]')) sheet.close(); };
    sheet.addEventListener('close', () => res(r), { once: true }); sheet.showModal();
  });
}

// ---- firmware ----
export const cmp = (a, b) => { const x = a.split('.').map(Number), y = b.split('.').map(Number); for (let i = 0; i < 3; i++) if ((x[i] || 0) !== (y[i] || 0)) return (x[i] || 0) - (y[i] || 0); return 0; };
async function loadBundled() { try { bundled = await (await fetch('firmware/version.json')).json(); } catch { bundled = null; } }
async function firmwareBytes() {
  if (!bundled) await loadBundled();
  if (!bundled) throw new Error('The firmware file is not on this device yet. Open the app once with internet.');
  const buf = await (await fetch('firmware/' + bundled.file)).arrayBuffer();
  if (await sha256(buf) !== bundled.sha256) throw new Error('The firmware download is damaged. Check for updates again with internet.');
  return new Uint8Array(buf);
}
// Windows has no driver for the chip's update connection, but its update drive works.
const WINDOWS = /Windows/.test(navigator.userAgent);
const BY_DRIVE = `<ol><li>Unplug the adapter.</li><li><a href="firmware/firmware.uf2" download="firmware.uf2">Download the firmware file</a></li>
  <li>Hold BOOT on the adapter while you plug it into the computer. A drive called <b>RPI-RP2</b> appears.</li>
  <li>Drag the file onto that drive. The drive disappears when it is installed.</li></ol>`;
async function installByDrive() {
  if (dev && dirty() && !(await saveNow())) return;
  sheet.innerHTML = `<h2 style="margin-top:0">Install firmware on Windows</h2>${BY_DRIVE}<p>Settings on the adapter are kept. Afterwards, press BOOT three times quickly to open setup mode, then connect.</p><button type="button" class="go wide" data-close>Done</button>`;
  sheet.onclick = e => { if (e.target.closest('[data-close]')) sheet.close(); };
  sheet.showModal();
}
async function runUpdate(fromSetup) {
  if (WINDOWS) return installByDrive();
  let bytes;
  try { bytes = await firmwareBytes(); } catch (e) { return toast(explain(e)); }
  const step = h => { sheet.innerHTML = h; };
  sheet.onclick = null; const noEsc = e => { if (busy) e.preventDefault(); }; sheet.addEventListener('cancel', noEsc);
  const wait = sel => new Promise(res => { $(sel).onclick = () => res(true); const c = $('#sheet [data-close]'); if (c) c.onclick = () => { sheet.close(); res(false); }; });
  try {
    if (fromSetup) {
      if (dirty() && !(await saveNow())) return;
      if (!(await ask(`Install firmware ${esc(bundled.version)}?`, 'Your settings stay on the adapter. Keep it plugged in until this finishes, about a minute.', 'Install'))) return;
      busy = true;
      await dev.toUpdater().catch(() => {});
      const old = dev; dev = null; await old.close();
      await new Promise(r => setTimeout(r, 1500));
    }
    let usb = fromSetup ? await knownUpdater() : null;
    if (!sheet.open) sheet.showModal();
    while (!usb) {
      busy = false;
      step(`<h2 style="margin-top:0">Allow the update</h2><p>The adapter is in update mode. Tap Continue and choose <b>RP2 Boot</b>.</p><p id="uerr" class="error"></p>
        <div class="actions pair"><button type="button" data-close>Cancel</button><button type="button" class="go" id="cont">Continue</button></div>`);
      if (!(await wait('#cont'))) { cur = saved = null; render(); return; }
      try { usb = await askUpdater(); } catch { usb = null; }
    }
    for (;;) {
      busy = true;
      step(`<h2 style="margin-top:0">Installing ${esc(bundled.version)}</h2><p>Keep the adapter plugged in.</p><progress max="1" value="0"></progress><p id="phase" class="soft">Starting</p>`);
      const weight = { Erasing: [0, .3], Writing: [.3, .5], Checking: [.8, .2] };
      const u = new Updater(usb);
      try {
        await u.open();
        await u.install(bytes, (ph, f) => { $('#sheet progress').value = weight[ph][0] + weight[ph][1] * f; $('#phase').textContent = ph; });
        await u.restart();
        break;
      } catch (e) {
        busy = false; await soon(usb.close(), 2000).catch(() => {});
        step(`<h2 style="margin-top:0">The update didn't finish</h2><p>${esc(explain(e))}</p><p>The adapter can't be damaged by this. Unplug it, hold its BOOT button while plugging it back in, then try again.</p>
          <details><summary>Install from a computer instead</summary>${BY_DRIVE}</details>
          <div class="actions pair"><button type="button" data-close>Close</button><button type="button" class="go" id="cont">Try again</button></div>`);
        if (!(await wait('#cont'))) { cur = saved = null; render(); return; }
        try { usb = await askUpdater(); } catch {}
      }
    }
    busy = false;
    step(`<h2 style="margin-top:0">Firmware ${esc(bundled.version)} installed</h2><p>${fromSetup ? 'The adapter restarts in setup mode. Tap Connect to carry on.' : 'Press BOOT on the adapter three times quickly to open setup mode, then connect.'}</p><button type="button" class="go wide" data-close>Done</button>`);
    $('#sheet [data-close]').onclick = () => sheet.close();
    cur = saved = null; render();
    if (fromSetup) setTimeout(async () => { const a = await Adapter.known().catch(() => null); if (a && !dev) { await connect(a); if (dev && sheet.open) sheet.close(); } }, 3500);
  } finally { busy = false; sheet.removeEventListener('cancel', noEsc); }
}

// ---- offline + app updates ----
const offlineReady = async () => { try { return !!(await caches.match(new URL('app.js', location.href).href)) && !!navigator.serviceWorker?.controller; } catch { return false; } };
let waiting = null;
async function setupWorker() {
  if (!('serviceWorker' in navigator)) return;
  const reg = await navigator.serviceWorker.register('sw.js');
  const watch = w => w?.addEventListener('statechange', () => { if (w.state === 'installed' && navigator.serviceWorker.controller) offer(w); });
  if (reg.waiting && navigator.serviceWorker.controller) offer(reg.waiting);
  watch(reg.installing); reg.addEventListener('updatefound', () => watch(reg.installing));
  let had = !!navigator.serviceWorker.controller;
  navigator.serviceWorker.addEventListener('controllerchange', () => { if (had && waiting) location.reload(); had = true; });
  navigator.storage?.persist?.().catch(() => {});
}
function offer(w) {
  waiting = w; if ($('#appnew')) return;
  const b = document.createElement('div'); b.id = 'appnew'; b.className = 'note';
  b.innerHTML = '<p>A new version of the app is downloaded.</p><button type="button">Restart the app</button>';
  b.querySelector('button').onclick = async () => { if (dirty() && dev && !(await saveNow())) return; waiting.postMessage('activate'); };
  main.before(b);
}
async function checkUpdates() {
  if (!navigator.onLine) return toast('No internet right now. Everything else still works.');
  try { const reg = await navigator.serviceWorker.getRegistration(); await reg.update(); await new Promise(r => setTimeout(r, 1200)); if (!waiting && !reg.installing) toast('You have the newest version'); }
  catch { toast('Could not reach GitHub. Try again later.'); }
}

// ---- events ----
document.addEventListener('click', async e => {
  const t = e.target.closest('button,a'); if (!t || sheet.contains(t)) return;
  const d = t.dataset;
  if (d.view) { view = d.view; render(); scrollTo(0, 0); }
  else if (d.profile) { profile = +d.profile; store.set('profile', profile); render(); }
  else if (d.key) chooseOutput(+d.key);
  else if (d.leave) { if (!(await saveNow())) return; const m = +d.leave; busy = true; await dev.leave(m).catch(() => {}); await dev.close(); dev = null; cur = saved = null; busy = false; render(); toast(`Ready for ${m === MODE.SWITCH ? 'Switch 2' : m === MODE.STEAM ? 'Steam' : m === MODE.MOUSE ? 'mouse mode' : 'your PC'}. You can unplug it now.`); }
  else switch (t.id) {
    case 'connect': try { await reconnect(await Adapter.ask()); } catch (x) { if (x?.name !== 'NotFoundError') $('#err').textContent = explain(x); else $('#err').textContent = 'No adapter was chosen. If the list was empty, check that its light is blue-green and the cable carries data.'; } break;
    case 'status': if (demo) { if (!keep) { cur = saved = null; demo = false; } else { demo = false; cur = saved = null; } render(); } break;
    case 'preview': demo = true; saved = defaults(); cur = clone(saved); render(); break;
    case 'repair': runUpdate(false); break;
    case 'save': saveNow(); break;
    case 'undo': cur = clone(saved); render(); break;
    case 'resetmap': edit(p => p.map = defaults().p[profile].map); break;
    case 'buzz': dev?.buzz(200 * P().rumble / 100).catch(x => toast(explain(x))); break;
    case 'update': runUpdate(true); break;
    case 'check': checkUpdates(); break;
    case 'export': { const u = URL.createObjectURL(new Blob([JSON.stringify({ app: 'steam-controller-adapter', settings: cur }, null, 1)], { type: 'application/json' })); const a = document.createElement('a'); a.href = u; a.download = 'controller-adapter-backup.json'; a.click(); setTimeout(() => URL.revokeObjectURL(u), 5000); break; }
    case 'import': $('#file').click(); break;
    case 'factory': if (await ask('Reset all settings?', 'All layouts go back to how they started. Nothing changes on the adapter until you save.', 'Reset')) { cur = defaults(); render(); } break;
  }
});
document.addEventListener('input', e => {
  const t = e.target, k = t.dataset.num, all = t.dataset.all;
  if (all) { cur[all] = +t.value; $('#o-' + all).textContent = t.value + '%'; $('#savebar').hidden = !dirty() || demo; }
  if (t.type === 'range' && k) { P()[k] = +t.value; $('#o-' + k).textContent = t.value + t.dataset.unit; $('#savebar').hidden = !dirty() || demo; }
});
document.addEventListener('change', async e => {
  const t = e.target;
  if (t.dataset.num && t.tagName === 'SELECT') edit(p => p[t.dataset.num] = +t.value);
  else if (t.dataset.inv) edit(p => p.invert ^= +t.dataset.inv);
  else if (t.id === 'letters') edit(p => { const m = t.checked ? [2, 1, 4, 3] : [1, 2, 3, 4]; m.forEach((v, i) => p.map[i] = v); });
  else if (t.id === 'padHaptics') edit((p, c) => c.padHaptics = +t.value);
  else if (t.id === 'mouseStick') edit((p, c) => c.mouseStick = +t.value);
  else if (t.id === 'scrollFlip') edit((p, c) => c.scrollFlip = +t.checked);
  else if (t.id === 'idle') edit((p, c) => c.idleOff = +t.value);
  else if (t.id === 'start') edit((p, c) => c.startMode = +t.value);
  else if (t.id === 'file' && t.files[0]) {
    try { const j = JSON.parse(await t.files[0].text()); const s = j?.settings; if (s) { s.idleOff ??= 0; s.mouseSpeed ??= 100; s.scrollSpeed ??= 100; s.scrollFlip ??= 0; s.mouseStick ??= 0; s.padHaptics ??= 0; } if (s?.p?.length === 2) s.p.push(defaults().p[2]); if (j?.app !== 'steam-controller-adapter' || !check(s)) throw 0; cur = decode(encode(s)); render(); toast('Backup loaded. Save to put it on the adapter.'); }
    catch { toast('That file is not a backup from this app.'); }
    t.value = '';
  }
});
navigator.usb?.addEventListener('disconnect', e => { if (dev?.usb === e.device) lost(dev); });
navigator.usb?.addEventListener('connect', async () => { if (!dev && !busy && !sheet.open) { const a = await Adapter.known().catch(() => null); if (a) reconnect(a); } });

await loadBundled();
render();
setupWorker().catch(() => {});
if ('usb' in navigator) { const a = await Adapter.known().catch(() => null); if (a) connect(a); }
