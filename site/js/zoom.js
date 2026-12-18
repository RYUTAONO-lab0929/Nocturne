// Full-size view of the GUI in a native <dialog>. The full-resolution file is fetched
// only when the dialog opens.
const FULL_SRC = 'assets/gui/full-1360.webp';

export function initZoom(doc) {
  const opener = doc.querySelector('[data-zoom-open]');
  const dialog = doc.querySelector('[data-zoom]');
  if (!opener || !dialog || typeof dialog.showModal !== 'function') return;
  const img = dialog.querySelector('[data-zoom-img]');
  const view = dialog.querySelector('[data-zoom-view]');
  const toggle = dialog.querySelector('[data-zoom-toggle]');
  const close = dialog.querySelector('[data-zoom-close]');
  let returnTo = null;

  const setActual = (on) => {
    view.classList.toggle('actual', on);
    toggle.setAttribute('aria-pressed', String(on));
    toggle.textContent = on ? '全体を表示' : '等倍で見る';
  };

  opener.hidden = false;
  opener.addEventListener('click', () => {
    returnTo = doc.activeElement;
    if (!img.getAttribute('src')) img.src = FULL_SRC;
    setActual(false);
    dialog.showModal();
    close.focus();
  });
  toggle.addEventListener('click', () => setActual(!view.classList.contains('actual')));
  close.addEventListener('click', () => dialog.close());
  dialog.addEventListener('close', () => { (returnTo || opener).focus(); });
  dialog.addEventListener('click', (e) => { if (e.target === dialog) dialog.close(); });
}
