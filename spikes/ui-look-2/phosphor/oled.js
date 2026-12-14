// A JS port of the OLED card renderer (kern/surface/oled.cpp, kern/personalities/step/oled_pages.cpp
// draw_card / draw_bar / draw_choice), to put a true 128 x 32 1-bit card beside its screen cell.
// Same layout constants, same fonts (oled-font.js is generated from kern/surface/fonts).
const OW = 128, OH = 32;
const K = {X: 3, Right: OW - 3, HeaderH: 12, NameY: 0, ValueY: 11, TagY: 3, ChipY: 13, ChipH: 9, CaretY: 23, BarY: 25, BarH: 7, LargeGap: 1};
K.BarX = K.X; K.BarW = K.Right - K.X;
function Oled() { this.b = new Uint8Array(OW * OH); }
Oled.prototype = {
  px(x, y, on = true) { if (x >= 0 && x < OW && y >= 0 && y < OH) this.b[y * OW + x] = on ? 1 : 0; },
  get(x, y) { return x >= 0 && x < OW && y >= 0 && y < OH && !!this.b[y * OW + x]; },
  fill(x, y, w, h, on = true) { for (let j = y; j < y + h; ++j) for (let i = x; i < x + w; ++i) this.px(i, j, on); },
  rect(x, y, w, h, on = true) { if (w <= 0 || h <= 0) return; this.fill(x, y, w, 1, on); this.fill(x, y + h - 1, w, 1, on); this.fill(x, y, 1, h, on); this.fill(x + w - 1, y, 1, h, on); },
  hline(x, y, w, on = true) { this.fill(x, y, w, 1, on); },
  invert(x, y, w, h) { for (let j = y; j < y + h; ++j) for (let i = x; i < x + w; ++i) this.px(i, j, !this.get(i, j)); },
  text(f, x, y, s, on = true, max = 64, sp = 0) {
    for (let k = 0; k < s.length && k < max; ++k) {
      let c = s.charCodeAt(k); if (c < 32 || c > 126) c = 63;
      const g = f.rows[c - 32];
      for (let j = 0; j < f.h; ++j) for (let i = 0; i < f.w; ++i) if (g[j] & (0x80 >> i)) this.px(x + i, y + j, on);
      x += f.w + sp;
    }
    return x;
  },
  dotted(x, y, w, period = 2, on = true) { for (let i = 0; i < w; i += period) this.px(x + i, y, on); },
  dither(x, y, w, h) { for (let j = y; j < y + h; ++j) for (let i = x; i < x + w; ++i) this.px(i, j, ((i + j) & 1) == 0); },
  chip(f, x, y, s, pad = 2) { const w = otw(f, s) + 2 * pad; this.fill(x, y - 1, w, f.h + 1); this.text(f, x + pad, y, s, false); return x + w; },
};
const otw = (f, s, sp = 0) => s.length ? s.length * (f.w + sp) - sp : 0;
const clamp01 = v => v < 0 ? 0 : v > 1 ? 1 : v;
const barX = v => K.BarX + Math.floor(clamp01(v) * (K.BarW - 2) + .5);
const MICRO = [[0b010, 0b101, 0b111, 0b101, 0b101], [0b110, 0b101, 0b110, 0b101, 0b110]];
function sceneMark(o, x, s, hot) {
  const bg = hot || o.get(x + 1, K.BarY + 1) || o.get(x, K.BarY + 1);
  o.fill(x - 1, K.BarY, 5, K.BarH, bg);
  for (let j = 0; j < 5; ++j) for (let i = 0; i < 3; ++i) if (MICRO[s][j] & (4 >> i)) o.px(x + i, K.BarY + 1 + j, !bg);
}
function drawBar(o, c) {
  const bip = c.bip, pos = barX(c.v), mid = barX(.5);
  o.dotted(K.BarX, K.BarY + 3, K.BarW, 2);
  let a = K.BarX, b = pos + 1;
  if (bip) { a = Math.min(pos, mid); b = pos < mid ? mid + 1 : pos + 1; }
  o.fill(a, K.BarY + 1, b - a + 1, K.BarH - 2);
  if (bip) { o.fill(mid, K.BarY, 2, 1); o.fill(mid, K.BarY + K.BarH - 1, 2, 1); }
  o.fill(pos, K.BarY, 2, K.BarH);
  if (c.base !== undefined && Math.abs(c.base - c.v) > .01) { const bx = barX(c.base); o.hline(bx - 1, K.CaretY, 4); o.hline(bx, K.CaretY + 1, 2); }
  (c.scenes || []).forEach(([l, v], s) => sceneMark(o, barX(v), s, false));
}
function drawChoice(o, c) {
  const n = c.names.length, idx = c.choice[0], slot = Math.floor(K.BarW / n), S = OLED_FONT_SMALL;
  if (c.names.every(s => otw(S, s) + 4 <= slot)) {
    c.names.forEach((s, i) => { const w = otw(S, s), x = K.BarX + i * slot + Math.floor((slot - w) / 2);
      if (i == idx) o.chip(S, x - 2, K.BarY + 1, s, 2); else o.text(S, x, K.BarY + 1, s); });
  }
}
function largeText(o, x, y, s, on, room) {
  const f = OLED_FONT_LARGE, sp = otw(f, s, K.LargeGap) <= room ? K.LargeGap : 0;
  o.text(f, x, y, s, on, Math.floor((room + sp) / (f.w + sp)), sp);
}
// c: {n, tag, val, v, base, bip, scenes, chip, held, touched, choice, names}
function drawCard(c) {
  const o = new Oled(), S = OLED_FONT_SMALL;
  if (c.held) o.fill(0, 0, OW, K.HeaderH);
  const ink = !c.held;
  let tagX = K.Right;
  if (c.tag) {
    const w = otw(S, c.tag); tagX = K.Right - 1 - w;
    if (c.touched) { o.fill(tagX - 1, K.TagY - 1, w + 2, S.h + 1, ink); o.text(S, tagX, K.TagY, c.tag, !ink); }
    else o.text(S, tagX, K.TagY, c.tag, ink);
  }
  largeText(o, K.X, K.NameY, c.n, ink, tagX - 4 - K.X);
  let chipX = K.Right;
  if (c.chip) { const cw = otw(S, c.chip) + 4; chipX = K.Right - cw; o.chip(S, chipX, K.ChipY + 1, c.chip, 2); }
  largeText(o, K.X, K.ValueY, c.val, true, chipX - 3 - K.X);
  if (c.choice) drawChoice(o, c); else drawBar(o, c);
  if (c.touched) o.rect(0, 0, OW, OH);
  return o;
}
// Paint an OLED at scale s (s x s squares, a hairline of black between pixels: the panel's grid).
function paintOled(o, x, y, s, col = "#F2F5FF") {
  rect(x - 6, y - 6, OW * s + 12, OH * s + 12, "#0B0B0C");
  rect(x, y, OW * s, OH * s, "#000");
  C.fillStyle = col;
  for (let j = 0; j < OH; ++j) for (let i = 0; i < OW; ++i) if (o.b[j * OW + i]) C.fillRect(x + i * s, y + j * s, s, s);
}
