# Nocturne sales page

This is a static, one-page site in plain HTML, CSS and ES modules. It has no build step and no dependencies, and it is separate from the plug-in code, its build and its release.

## Run it locally

```bash
python3 -m http.server 8765 --directory site
```

Then open <http://localhost:8765/>.

## Where things live

| What | Where |
|---|---|
| Sales state (status, date, price, purchase URL, support URL) | the `#release-data` JSON block in `index.html`. Unknown values stay `null`. |
| Demo audio | `<li>` items inside `[data-demos]` in `index.html`; a commented example sits there. Files go in `assets/audio/`. |
| GUI images | `assets/gui/`, made from the real editor render `tests/fixtures/gui/editor_default.png` and the step editor render `step_editor_specimen.png`. |
| OG image | `assets/og.jpg`, 1200×630 |

### Rules the code enforces

- The page shows "購入" (buy), a price and a buy button only when all of these hold:
  - `status` is `"available"`;
  - the release date is in YYYY-MM-DD format;
  - the price label has both a currency and tax wording (税込 / 税抜);
  - the purchase URL uses https.
- Anything less shows 「販売情報を確認中です。」 ("sales information is being checked") and no link. See `js/release.js`.
- With no demos, the page shows the "preparing demos" text. There is no listen link and no empty player, and the hero button goes to the synthesis section instead.
- Audio is never fetched or played until the play button is pressed. Picking a track only selects it.
- Set `data-keyup` (seconds) on a demo only when the recording log confirms when the keys were released.

## Before going public

- Remove `noindex`.
- Add `canonical`, `og:url` and an absolute `og:image`.
- Re-check the validation wording against the build being sold: Ableton Live 12.4.17 was tested on commit 7adb20e (PR #274).
