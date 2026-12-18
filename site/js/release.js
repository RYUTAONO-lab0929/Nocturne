// Sales state. Unknown values stay null; a purchase link appears only when every
// required value is present and valid. A date alone never opens sales.

export function readRelease(doc) {
  const node = doc.getElementById('release-data');
  try { return JSON.parse(node ? node.textContent : '{}') || {}; } catch { return {}; }
}

function httpsUrl(value) {
  if (typeof value !== 'string') return null;
  try { const u = new URL(value); return u.protocol === 'https:' ? u.href : null; } catch { return null; }
}

export function isPurchasable(d) {
  if (!d || d.status !== 'available') return false;
  const dateOk = typeof d.releaseDate === 'string' && /^\d{4}-\d{2}-\d{2}$/.test(d.releaseDate)
    && !Number.isNaN(Date.parse(d.releaseDate));
  const price = typeof d.priceLabel === 'string' ? d.priceLabel.trim() : '';
  const priceOk = price !== '' && /[¥$€£]|円|JPY|USD|EUR|GBP/.test(price) && /税込|税抜|tax/i.test(price);
  return dateOk && priceOk && httpsUrl(d.purchaseUrl) !== null;
}

function para(doc, cls, text) {
  const p = doc.createElement('p');
  p.className = cls;
  p.textContent = text;
  return p;
}

export function applyRelease(doc, d) {
  const body = doc.querySelector('[data-release-body]');
  const support = httpsUrl(d && d.supportUrl);
  if (support) {
    const list = doc.querySelector('[data-footer-links]');
    const li = doc.createElement('li');
    const a = doc.createElement('a');
    a.href = support; a.rel = 'noopener'; a.textContent = 'サポート';
    li.append(a); list && list.append(li);
  }
  if (!body || !d || d.status !== 'available') return 'development';
  if (!isPurchasable(d)) {
    body.replaceChildren(para(doc, 'body', '販売情報を確認中です。'));
    return 'checking';
  }
  const facts = doc.createElement('div');
  facts.className = 'release-facts';
  facts.append(para(doc, 'price', d.priceLabel.trim()), para(doc, 'note', `発売日　${d.releaseDate}`));
  const buy = doc.createElement('a');
  buy.className = 'button'; buy.href = httpsUrl(d.purchaseUrl); buy.rel = 'noopener';
  buy.textContent = 'Nocturneを購入する';
  body.replaceChildren(facts, buy);
  const nav = doc.querySelector('[data-release-nav]');
  if (nav) nav.textContent = '購入';
  return 'available';
}
