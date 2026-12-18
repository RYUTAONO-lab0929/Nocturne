// Entry point. The page is complete without JavaScript; this only adds behaviour.
import { readRelease, applyRelease } from './release.js';
import { readDemos, applyDemoState } from './demos.js';
import { initPlayer } from './player.js';
import { initZoom } from './zoom.js';
import { initReveal } from './reveal.js';

function start() {
  applyRelease(document, readRelease(document));
  const demos = readDemos(document);
  applyDemoState(document, demos);
  if (demos.length > 0) initPlayer(document, demos);
  initZoom(document);
  initReveal(document, window);
}

if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', start);
else start();
