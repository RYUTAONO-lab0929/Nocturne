// Demo player: one shared HTMLAudioElement. Nothing plays until the play button is pressed.
// Selecting a track only selects it; switching stops and rewinds; stale events are ignored.
const SVG_NS = 'http://www.w3.org/2000/svg';
const ICON_PLAY = 'M6 4l14 8-14 8z';
const ICON_PAUSE = 'M6 4h4v16H6zM14 4h4v16h-4z';

export function fmt(sec) {
  if (!Number.isFinite(sec) || sec < 0) sec = 0;
  const s = Math.floor(sec);
  return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}`;
}
const spoken = (sec) => { const s = Math.floor(Math.max(0, sec || 0)); return `${Math.floor(s / 60)}分${s % 60}秒`; };

function el(doc, tag, props = {}, ...kids) {
  const n = doc.createElement(tag);
  for (const [k, v] of Object.entries(props)) {
    if (k === 'class') n.className = v; else if (k === 'text') n.textContent = v; else n.setAttribute(k, v);
  }
  n.append(...kids);
  return n;
}

export function initPlayer(doc, demos) {
  const root = doc.querySelector('[data-player]');
  const fallback = doc.querySelector('[data-demos]');
  if (!root) return null;
  const audio = new Audio();
  audio.preload = 'none';
  let index = 0;
  let token = 0;          // bumps on every switch; events from an older source are dropped
  let state = 'idle';     // idle | loading | playing | paused | ended | error
  let dragging = false;
  let duration = null;

  // Build UI
  const path = doc.createElementNS(SVG_NS, 'path');
  const svg = doc.createElementNS(SVG_NS, 'svg');
  svg.setAttribute('viewBox', '0 0 24 24'); svg.setAttribute('aria-hidden', 'true'); svg.append(path);
  const play = el(doc, 'button', { type: 'button', class: 'play' }, svg);
  const title = el(doc, 'p', { class: 'now-title' });
  const desc = el(doc, 'p', { class: 'now-desc' });
  const seekId = 'demo-seek';
  const seekLabel = el(doc, 'label', { for: seekId, class: 'visually-hidden', text: '再生位置' });
  const seek = el(doc, 'input', { type: 'range', id: seekId, class: 'seek', min: '0', max: '0', step: '1', value: '0' });
  seek.disabled = true;
  const keyDot = el(doc, 'span', { class: 'keyup', 'aria-hidden': 'true' });
  const keyLabel = el(doc, 'span', { class: 'keyup-label', text: '鍵盤を離す' });
  const seekWrap = el(doc, 'div', { class: 'seek-wrap' }, seekLabel, seek, keyDot, keyLabel);
  const time = el(doc, 'p', { class: 'time' });
  const status = el(doc, 'p', { class: 'player-status', 'aria-live': 'polite' });
  const detail = el(doc, 'a', { class: 'text-button' });
  const meta = el(doc, 'div', { class: 'player-meta' }, detail, time);
  const errorBox = el(doc, 'div', { class: 'player-error', role: 'alert' });
  errorBox.hidden = true;
  const retry = el(doc, 'button', { type: 'button', class: 'text-button', text: '再試行' });
  errorBox.append(el(doc, 'span', { text: '音源を読み込めませんでした' }), retry);
  const now = el(doc, 'div', { class: 'player-now' }, play, el(doc, 'div', {}, title, desc), seekWrap, meta);
  const list = el(doc, 'ul', { class: 'tracks' });
  const buttons = demos.map((d, i) => {
    const b = el(doc, 'button', { type: 'button', 'aria-pressed': 'false' },
      el(doc, 'span', { class: 'num', text: d.title.split(/[\s　]/)[0] }),
      el(doc, 'span', { text: d.title.split(/[\s　]/).slice(1).join(' ') || d.title }),
      el(doc, 'span', { class: 'state' }));
    b.addEventListener('click', () => select(i));
    list.append(el(doc, 'li', {}, b));
    return b;
  });
  root.replaceChildren(now, errorBox, status);
  if (demos.length > 1) root.append(list);
  root.hidden = false;
  if (fallback) fallback.hidden = true;

  // Mini bar
  const mini = doc.querySelector('[data-minibar]');
  const miniTitle = doc.querySelector('[data-minibar-title]');
  const miniPause = doc.querySelector('[data-minibar-pause]');
  let playerVisible = true;
  const updateMini = () => {
    if (!mini) return;
    const show = state === 'playing' && !playerVisible;
    mini.hidden = !show;
    doc.body.classList.toggle('has-minibar', show);
    if (show) miniTitle.textContent = demos[index].title;
  };
  if (mini && 'IntersectionObserver' in globalThis) {
    new IntersectionObserver(([e]) => { playerVisible = e.isIntersecting; updateMini(); }).observe(root);
  }
  miniPause?.addEventListener('click', () => audio.pause());

  function render() {
    const d = demos[index];
    const playing = state === 'playing';
    path.setAttribute('d', playing ? ICON_PAUSE : ICON_PLAY);
    play.setAttribute('aria-label', `${playing ? '一時停止' : '再生'}：${d.title}`);
    play.disabled = state === 'loading';
    title.textContent = d.title;
    desc.textContent = d.desc;
    const dur = duration;
    seek.disabled = !(dur > 0);
    seek.max = String(dur > 0 ? Math.floor(dur) : 0);
    if (!dragging) seek.value = String(Math.floor(audio.currentTime || 0));
    const pct = dur > 0 ? (Number(seek.value) / dur) * 100 : 0;
    seek.style.setProperty('--pct', `${pct}%`);
    seek.setAttribute('aria-valuetext', `${spoken(Number(seek.value))} / ${spoken(dur || 0)}`);
    time.textContent = dur > 0 ? `${fmt(Number(seek.value))} / ${fmt(dur)}` : '';
    const showKey = dur > 0 && d.keyUpSec !== null && d.keyUpSec > 0 && d.keyUpSec < dur;
    keyDot.hidden = keyLabel.hidden = !showKey;
    if (showKey) { const at = `${(d.keyUpSec / dur) * 100}%`; keyDot.style.left = at; keyLabel.style.left = at; }
    if (d.detailHref) { detail.hidden = false; detail.href = d.detailHref; detail.textContent = `${d.detailLabel || '詳しく'} →`; }
    else detail.hidden = true;
    errorBox.hidden = state !== 'error';
    buttons.forEach((b, i) => {
      b.setAttribute('aria-pressed', String(i === index));
      b.querySelector('.state').textContent = i === index ? (playing ? '再生中' : '選択中') : '';
    });
    updateMini();
  }

  function load(i) {
    token += 1;
    index = i;
    state = 'idle';
    duration = null; // the real length comes from loadedmetadata; nothing is shown before it
    audio.pause();
    audio.src = demos[i].src;
    audio.currentTime = 0;
    render();
  }

  function select(i) {
    if (i === index && state !== 'error') return;
    load(i);
    status.textContent = `${demos[i].title} を選択しました`;
  }

  function bind() {
    audio.addEventListener('loadedmetadata', () => { duration = Number.isFinite(audio.duration) ? audio.duration : null; render(); });
    audio.addEventListener('durationchange', () => { duration = Number.isFinite(audio.duration) ? audio.duration : null; render(); });
    audio.addEventListener('timeupdate', () => render());
    audio.addEventListener('playing', () => { state = 'playing'; render(); });
    audio.addEventListener('waiting', () => { if (state === 'playing') { state = 'loading'; render(); } });
    audio.addEventListener('pause', () => { if (state === 'playing' || state === 'loading') { state = 'paused'; render(); } });
    audio.addEventListener('ended', () => { state = 'ended'; audio.currentTime = 0; render(); });
    audio.addEventListener('error', () => { if (audio.getAttribute('src')) { state = 'error'; status.textContent = '音源を読み込めませんでした'; render(); } });
  }
  bind();

  play.addEventListener('click', () => {
    if (state === 'playing') { audio.pause(); return; }
    const t = token;
    state = 'loading'; render();
    audio.play().catch(() => { if (t === token && state === 'loading') { state = 'paused'; render(); } });
  });
  retry.addEventListener('click', () => { const i = index; load(i); audio.load(); });
  seek.addEventListener('input', () => { dragging = true; render(); });
  seek.addEventListener('change', () => { dragging = false; audio.currentTime = Number(seek.value); render(); });

  load(0);
  return { audio, select, get state() { return state; } };
}
