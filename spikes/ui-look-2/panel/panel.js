// KERN direction A, "Instrument panel": shared data and builders. Data = the demo as on the current screens
// (look-impl/impl-01, impl-02). Track colours are ipc/palette.hpp; the screen prints them desaturated.
const PAL = ["#FF7A1A","#FFB000","#F5E50A","#A6E22E","#2BD46B","#1FE0B0","#18D4F0","#3A9BFF",
             "#4A63FF","#7A5CFF","#A64DFF","#D445F0","#FF3DB8","#FF7AA8","#E8C48A","#C8D8E8"];
const TRACKS = [
  {n:"KICK",   m:"BD 909",   c:0,  len:16, lvl:.82, steps:[0,4,8,12], lock:[12]},
  {n:"SNARE",  m:"SD NOISE", c:2,  len:16, lvl:.70, steps:[4,12]},
  {n:"CLAP",   m:"SNARE",    c:13, len:32, lvl:.62, steps:[28]},
  {n:"HAT CL", m:"HH METAL", c:6,  len:16, lvl:.55, steps:[2,6,10,14]},
  {n:"HAT OP", m:"HH METAL", c:5,  len:16, lvl:.50, steps:[14]},
  {n:"PERC",   m:"FM PERC",  c:10, len:12, lvl:.58, steps:[0,3,7,10]},
  {n:"BASS",   m:"VA MONO",  c:4,  len:32, lvl:.76, steps:[0,3,6,8,11,14,16,19,22,25,27,28,30], lock:[3,8,11,16,22,27], arp:1},
  {n:"CHORDS", m:"VA POLY",  c:9,  len:32, lvl:.60, steps:[0,10,16,26], arp:1},
];
const BANK2 = [8,7,13,12,10,11,6,15];
const PATTERNS = [{n:"INTRO",c:7},{n:"GROOVE",c:6},{n:"BREAK",c:10},{n:"BUILD",c:1},{n:"DROP",c:12},{n:"OUTRO",c:15},null,null];

// Track colours as printed ID marks: same hue as the pad, chroma reduced, lightness fixed, so no hue
// out-shouts the ink or the signal. pad = full colour (hardware), screen = this.
function idc(hex) {
  const v = parseInt(hex.slice(1), 16), r = (v >> 16 & 255) / 255, g = (v >> 8 & 255) / 255, b = (v & 255) / 255;
  const mx = Math.max(r, g, b), mn = Math.min(r, g, b); let h = 0;
  if (mx !== mn) { const d = mx - mn;
    h = mx === r ? (g - b) / d + (g < b ? 6 : 0) : mx === g ? (b - r) / d + 2 : (r - g) / d + 4; h /= 6; }
  // chroma capped at 50 %, lightness lifted to 62 % (pale hues keep up to 76 %, so ice stays apart from sky)
  const L = (mx + mn) / 2, S = mx === mn ? 0 : (mx - mn) / (1 - Math.abs(2 * L - 1));
  const s = Math.min(S, .50), l = Math.max(.62, Math.min(L, .76));
  return `hsl(${Math.round(h * 360)},${Math.round(s * 100)}%,${Math.round(l * 100)}%)`;
}
const ID = i => idc(PAL[i]);

const B = null;               // = document.body, resolved at call time (panel.js loads in <head>)
function el(parent, cls, css, html) {
  const e = document.createElement("div");
  if (cls) e.className = cls;
  e.style.cssText = css || "";
  if (html !== undefined) e.innerHTML = html;
  (parent || document.body).appendChild(e); return e;
}
const R = (x, y, w, h, bg, extra = "") => el(B, "", `left:${x}px;top:${y}px;width:${w}px;height:${h}px;background:${bg};${extra}`);
// text whose *cap top* sits at y (Barlow Condensed: cap height .70 em, ascent ~.9 em in a 1.0 line box)
const T = (x, y, size, txt, css = "", cls = "") => el(B, cls, `left:${x}px;top:${Math.round(y - size * .155)}px;font-size:${size}px;${css}`, txt);
const TR = (xr, y, size, txt, css = "", cls = "") => el(B, cls, `right:${1280 - xr}px;top:${Math.round(y - size * .155)}px;font-size:${size}px;text-align:right;${css}`, txt);
const TC = (xc, w, y, size, txt, css = "", cls = "") => el(B, cls, `left:${xc - w / 2}px;width:${w}px;top:${Math.round(y - size * .155)}px;font-size:${size}px;text-align:center;${css}`, txt);
const HL = (x, y, w, c = "var(--rule)") => R(x, y, w, 1, c);
const VL = (x, y, h, c = "var(--rule)") => R(x, y, 1, h, c);
// registration mark: a 1 px cross at a grid intersection
const REG = (x, y, a = 6, c = "var(--ink3)") => { R(x - a, y, 2 * a + 1, 1, c); R(x, y - a, 1, 2 * a + 1, c); };
// the hand: four corner brackets around a rect (crop marks), 2 px ink
function HAND(x, y, w, h, o = 4, a = 10, c = "var(--ink)") {
  const x0 = x - o, y0 = y - o, x1 = x + w + o, y1 = y + h + o;
  for (const [cx, cy, sx, sy] of [[x0, y0, 1, 1], [x1, y0, -1, 1], [x0, y1, 1, -1], [x1, y1, -1, -1]]) {
    R(sx > 0 ? cx : cx - a, sy > 0 ? cy : cy - 2, a, 2, c);
    R(sx > 0 ? cx : cx - 2, sy > 0 ? cy : cy - a, 2, a, c);
  }
}
// diagonal hatch (probability, ghost): NanoVG image pattern of a 6 px tile
const HATCH = (c, gap = 5) => `repeating-linear-gradient(135deg, ${c} 0 1.5px, transparent 1.5px ${gap}px)`;

// Engraved scale: baseline, minor ticks every 10 %, majors at 0/50/100, a 2 px run from the origin to the
// value and a needle. v 0..1; bip: origin at the centre; ghost: the unlocked base value (hollow mark).
function SCALE(x, y, w, v, o = {}) {
  const ink = o.ink || "var(--ink)", dim = o.dim || "var(--ink3)";
  HL(x, y, w + 1, dim);
  for (let i = 0; i <= 10; ++i) {
    const tx = Math.round(x + w * i / 10), major = i % 5 === 0;
    R(tx, y - (major ? 6 : 3), 1, major ? 6 : 3, dim);
  }
  const org = o.bip ? .5 : 0, a = Math.min(org, v), b = Math.max(org, v);
  R(Math.round(x + w * a), y - 1, Math.max(2, Math.round(w * (b - a))), 3, ink);
  const nx = Math.round(x + w * v);
  R(nx - 1, y - (o.nh || 11), 3, (o.nh || 11) + 4, ink);
  if (o.ghost !== undefined) {
    const gx = Math.round(x + w * o.ghost);
    el(B, "", `left:${gx - 4}px;top:${y + 5}px;width:0;height:0;border-left:4px solid transparent;border-right:4px solid transparent;border-bottom:6px solid ${ink}`);
  }
}

// ---------------------------------------------------------------- header (56 px, cells on the 80 px module)
function header(o) {
  // cells: [0,160) wordmark, [160,320) mode, [320,720) the hand's readout, [720,800) launch Q,
  // [800,880) bar, [880,960) beat, [960,1120) tempo, [1120,1200) play, [1200,1280) cpu
  for (const x of [160, 320, 720, 800, 880, 960, 1120, 1200]) VL(x, 0, 56);
  HL(0, 56, 1280);
  // wordmark: the name, set, not decorated
  T(16, 14, 26, "KERN", "font-weight:700;letter-spacing:.06em");
  T(17, 41, 12, o.project || "DEMO", "font-weight:500;letter-spacing:.04em;color:var(--ink3)");
  // mode: one whole cell is the touch target (the old chip was 26 px tall)
  T(176, 10, 12, "MODE", "", "lg");
  T(176, 26, 20, o.mode || "STEP SEQ", "font-weight:600");
  el(B, "", `left:292px;top:30px;width:0;height:0;border-left:6px solid transparent;border-right:6px solid transparent;border-top:7px solid var(--ink2)`);
  // the hand's readout: what the touched Q-Link does, with its scale
  const h = o.hand;
  HAND(321, 1, 398, 54, -1, 12);
  T(336, 10, 12, h.q + " · " + h.ctx, "", "lg");
  T(336, 26, 22, h.n, "font-weight:600");
  if (h.tag) { const tw = 40;
    R(336 + h.n.length * 11 + 10, 25, tw, 18, "var(--ink)");
    TC(336 + h.n.length * 11 + 10 + tw / 2, tw, 29, 12, h.tag, "color:var(--ground);font-weight:700;letter-spacing:.06em"); }
  TR(560, 13, 40, h.v, "font-weight:600");
  SCALE(576, 38, 128, h.pos, {bip: h.bip, ghost: h.ghost});
  // launch quantize
  T(736, 10, 12, "LAUNCH", "", "lg");
  T(736, 26, 20, "1 BAR");
  // bar.beat counter
  T(816, 10, 12, "BAR", "", "lg");
  T(816, 26, 20, o.bar || "008.3");
  // beat: four printed squares, the current one inked
  T(896, 10, 12, "BEAT", "", "lg");
  for (let i = 0; i < 4; ++i) R(896 + i * 14, 28, 10, 14, i === (o.beat ?? 2) ? "var(--ink)" : "var(--field)");
  // tempo
  T(976, 10, 12, "TEMPO", "", "lg");
  T(976, 22, 34, "124.0", "font-weight:600");
  T(1064, 36, 13, "BPM", "color:var(--ink3);font-weight:500");
  // play: transport running = reversed cell
  R(1121, 0, 79, 56, "var(--ink)");
  el(B, "", `left:1151px;top:16px;width:0;height:0;border-top:12px solid transparent;border-bottom:12px solid transparent;border-left:20px solid var(--ground)`);
  // cpu
  T(1216, 10, 12, "CPU", "", "lg");
  T(1216, 26, 16, (o.cpu || 29) + "%", "font-weight:500;color:var(--ink2)");
  R(1216, 44, 48, 2, "var(--field)"); R(1216, 44, Math.round(48 * (o.cpu || 29) / 100), 2, "var(--ink2)");
}

// ---------------------------------------------------------------- Q-Link strip (688..800, 8 x 160)
function strip(o) {
  HL(0, 688, 1280);
  // band: title left, banks right (each bank 100 px, the active one marked on the rule)
  const banks = ["SOUND", "FILTER / AMP", "FX / SENDS", "TRIG"];
  banks.forEach((n, i) => {
    const x = 880 + i * 100, on = i === o.bank;
    TC(x + 50, 100, 696, 13, n, `font-weight:${on ? 600 : 500};letter-spacing:.03em;color:${on ? "var(--ink)" : "var(--ink3)"}`);
    if (on) R(x + 12, 687, 76, 3, "var(--ink)");
  });
  o.band();
  HL(0, 712, 1280, "var(--faint)");
  o.cells.forEach((c, i) => {
    const x = i * 160, hand = o.touch === i;
    if (i) VL(x, 712, 88);
    if (hand) R(x + 1, 713, 159, 87, "var(--ink)");
    const ink = hand ? "var(--ground)" : "var(--ink)", ink2 = hand ? "var(--ground)" : "var(--ink2)", ink3 = hand ? "#5d574e" : "var(--ink3)";
    T(x + 16, 723, 14, c.n, `font-weight:${hand ? 700 : 500};letter-spacing:.03em;color:${ink2}`);
    TR(x + 144, 724, 11, "Q" + (i + 1), `color:${ink3}`, "m");
    const vs = T(x + 16, 742, 30, c.val, `font-weight:600;color:${ink}`);
    if (c.u) T(x + 18 + c.val.length * 14.3, 755, 15, c.u, `font-weight:500;color:${ink2}`);
    SCALE(x + 16, 787, 128, c.v, {bip: c.bip, ghost: c.ghost, ink, dim: ink3, nh: 9});
  });
  if (o.touch !== undefined) HAND(o.touch * 160 + 1, 713, 158, 86, 3, 12);
  for (let i = 1; i < 8; ++i) REG(i * 160, 712, 4);
}

// ---------------------------------------------------------------- tiny keyboard (two octaves, hairline)
function keys(x, y, held, col) {
  const W = 10, H = 36, white = [0, 2, 4, 5, 7, 9, 11];
  for (let o = 0; o < 2; ++o) white.forEach((s, i) => {
    const k = o * 12 + s, kx = x + (o * 7 + i) * W;
    R(kx, y, W + 1, H, held.includes(k) ? col : "transparent", "box-shadow:inset 0 0 0 1px var(--ink3)");
  });
  const black = [[1, 1], [3, 2], [6, 4], [8, 5], [10, 6]];
  for (let o = 0; o < 2; ++o) black.forEach(([s, after]) => {
    const k = o * 12 + s, kx = x + (o * 7 + after) * W - 3;
    R(kx - 1, y, 9, 23, "var(--ground)");
    R(kx, y, 7, 22, held.includes(k) ? col : "var(--ink2)");
  });
}
