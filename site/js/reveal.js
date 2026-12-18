// One-time fade-in for later chapters' headings and images. Body text and controls are
// never hidden. Turned off entirely for reduced motion or without IntersectionObserver.

export function initReveal(doc, win) {
  const reduce = win.matchMedia && win.matchMedia('(prefers-reduced-motion: reduce)').matches;
  if (reduce || !('IntersectionObserver' in win)) return;
  const items = doc.querySelectorAll('.reveal');
  const io = new win.IntersectionObserver((entries) => {
    for (const e of entries) {
      if (e.isIntersecting) { e.target.classList.add('is-in'); io.unobserve(e.target); }
    }
  }, { threshold: 0.1 });
  items.forEach((el) => io.observe(el));
  doc.documentElement.classList.add('motion');
}
