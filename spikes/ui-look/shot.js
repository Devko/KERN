// Renders the mock pages to PNG at 1280x800 with headless Chrome (Playwright).
//   node spikes/ui-look/shot.js OUT_DIR perform step mixer navigate board
//   PREFIX=clip- node spikes/ui-look/shot.js OUT_DIR clip/matrix   (file name = PREFIX + base name)
// CHROME=/path/to/chrome overrides the browser; SCALE=2 for 2x crops.
// H=1040 for a taller page (the flow storyboard).
//   PREFIX=flow- H=1040 node spikes/ui-look/shot.js OUT_DIR flow/1-start flow/2-cancel ...
const path = require('path');
const { chromium } = require(process.env.PLAYWRIGHT || 'playwright');
(async () => {
  const [out, ...names] = process.argv.slice(2);
  const b = await chromium.launch({ executablePath: process.env.CHROME, args: ['--allow-file-access-from-files'] });
  const p = await b.newPage({ viewport: { width: 1280, height: +(process.env.H || 800) }, deviceScaleFactor: +(process.env.SCALE || 1) });
  p.on('pageerror', e => console.error(e.message));
  for (const n of names) {
    await p.goto('file://' + path.join(__dirname, n + '.html'));
    await p.evaluate(() => document.fonts.ready);
    await p.waitForTimeout(150);
    await p.screenshot({ path: path.join(out, (process.env.PREFIX || 'look-') + path.basename(n) + '.png') });
    console.log('wrote', n);
  }
  await b.close();
})();
