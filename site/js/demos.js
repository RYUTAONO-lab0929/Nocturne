// Demo takes live in index.html as <li> items inside [data-demos]; that list is the
// only place they are defined, and it also works without JavaScript.

export function readDemos(doc) {
  return [...doc.querySelectorAll('[data-demos] > li[data-src]')].map((li, i) => {
    const num = (v) => (v !== undefined && v !== '' && Number.isFinite(Number(v)) ? Number(v) : null);
    return {
      id: li.dataset.id || `demo-${i + 1}`,
      title: li.dataset.title || `Demo ${i + 1}`,
      src: li.dataset.src,
      desc: li.dataset.desc || '',
      durationSec: num(li.dataset.duration),
      keyUpSec: num(li.dataset.keyup),
      detailHref: li.dataset.href || null,
      detailLabel: li.dataset.hrefLabel || null,
    };
  });
}

export function applyDemoState(doc, demos) {
  if (demos.length === 0) return; // static HTML already shows the "no demos yet" state
  doc.querySelector('.nav-listen')?.removeAttribute('hidden');
  const cta = doc.querySelector('[data-hero-cta]');
  if (cta) { cta.href = '#sound'; cta.firstChild.textContent = '音色を聴く '; }
  doc.querySelector('[data-sound-empty]')?.setAttribute('hidden', '');
  doc.querySelector('[data-sound-ready]')?.removeAttribute('hidden');
  doc.querySelector('[data-back-to-sound]')?.removeAttribute('hidden');
}
