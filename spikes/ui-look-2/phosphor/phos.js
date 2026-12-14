// KERN "Phosphor": shared drawing kit for the mock screens. Everything is drawn on one <canvas>
// with the calls NanoVG has (fillRect = nvgRect+nvgFill, strokes, paths, fillText with a TTF),
// so the mock is a near line-for-line sketch of the kern-ui draw code. No shadows, no gradients
// except the persistence trail (a linear gradient = nvgLinearGradient).

// ---------------------------------------------------------------- display colour: one hue, levels
// The display colour is a warm white with an amber cast (a P4-ish phosphor, not green, not grey).
// All structure and text are intensity levels of it on true black.
const DISP = [255, 238, 212];
const P = l => `rgb(${Math.round(DISP[0] * l)},${Math.round(DISP[1] * l)},${Math.round(DISP[2] * l)})`;
const L6 = P(1.0), L5 = P(0.80), L4 = P(0.56), L3 = P(0.36), L2 = P(0.21), L1 = P(0.11), L0 = P(0.055);
// Meaning colours (and nothing else): armed/queued, record/delete. Track identity = pad palette.
const ARM = "#46D2E6", ARM_DIM = "#1E5A63", REC = "#FF4A3A";
const PAL = ["#FF7A1A","#FFB000","#F5E50A","#A6E22E","#2BD46B","#1FE0B0","#18D4F0","#3A9BFF",
             "#4A63FF","#7A5CFF","#A64DFF","#D445F0","#FF3DB8","#FF7AA8","#E8C48A","#C8D8E8"];
// demo.cpp maps its defs to ipc/palette.hpp by this table
const HUE = [0, 6, 2, 10, 4, 13, 8, 3, 1, 5, 11, 7, 14, 12, 9, 15];
const tcol = c => PAL[HUE[c & 15]];

// ---------------------------------------------------------------- data (kern/ui/data/demo.cpp)
function hash01(x) { x = (x ^ 61) ^ (x >>> 16); x = Math.imul(x, 9); x ^= x >>> 4; x = Math.imul(x, 0x27d4eb2d); x ^= x >>> 15; return ((x >>> 0) % 10000) / 10000; }
const TRACKS = [
  {n:"KICK",  m:"BD 909",   c:0,  len:16, lvl:.82}, {n:"SNARE", m:"SD NOISE", c:2, len:16, lvl:.70},
  {n:"CLAP",  m:"SNARE",    c:5,  len:32, lvl:.62}, {n:"HAT CL",m:"HH METAL", c:1, len:16, lvl:.55},
  {n:"HAT OP",m:"HH METAL", c:9,  len:16, lvl:.50}, {n:"PERC",  m:"FM PERC",  c:3, len:12, lvl:.58},
  {n:"BASS",  m:"VA MONO",  c:4,  len:32, lvl:.76, arp:1}, {n:"CHORDS",m:"VA POLY", c:14, len:32, lvl:.60, arp:1},
];
const BANK2 = [8, 7, 13, 12, 10, 11, 6, 15];
function trigs(t, v) {
  switch (t) {
  case 0: return [0, 4, 8, 12].concat(v % 3 == 2 ? [10] : []);
  case 1: return [4, 12].concat(v >= 1 ? [15] : []);
  case 2: return v >= 2 ? [12, 28, 30] : [28];
  case 3: return [2, 6, 10, 14].concat(v >= 1 ? [0, 8] : []);
  case 4: return v >= 1 ? [6, 14] : [14];
  case 5: return [0, 3, 7, 10];
  case 6: { const b = [0, 3, 6, 8, 11, 14, 16, 19, 22, 24, 27, 30]; if (v % 2 == 0) return b;
            return b.filter(i => ![6, 22].includes(i)).concat([29]).sort((a, b) => a - b); }
  case 7: return v >= 3 ? [0, 6, 16, 22] : [0, 10, 16, 26];
  }
}
const vel = (t, st) => st % 4 == 0 ? 100 + Math.floor(hash01(t * 97 + st) * 27) : 58 + Math.floor(hash01(t * 131 + st) * 50);
const PATS = [["INTRO", 7], ["GROOVE", 6], ["BREAK", 10], ["BUILD", 1], ["DROP", 12], ["OUTRO", 15]];
const pcol = i => PAL[PATS[i][1]];
const NOTE_NAMES = ["C","C#","D","D#","E","F","F#","G","G#","A","A#","B"];
const BASS_NOTES = [33, 33, 45, 33, 36, 33, 40, 38, 33, 33, 45, 43, 36, 33, 31, 33];
const bassNote = st => BASS_NOTES[st % 16] + (st >= 16 && st % 16 == 8 ? 3 : 0);
// MIDI 33 = A1 (C1 = 24)
const nn = m => NOTE_NAMES[m % 12] + (Math.floor(m / 12) - 1);

// ---------------------------------------------------------------- canvas + text
let C;   // the 2D context
async function boot(draw) {
  const faces = [
    new FontFace("KF13", "url(fonts/KernFixed-13B.ttf)"),
    new FontFace("KF7", "url(fonts/KernFixed-7.ttf)"),
    new FontFace("B612M", "url(fonts/B612Mono-Bold.ttf)", {weight: "700"}),
  ];
  for (const f of faces) document.fonts.add(await f.load());
  const cv = document.createElement("canvas");
  const dpr = window.devicePixelRatio || 1;
  cv.width = 1280 * dpr; cv.height = 800 * dpr;
  cv.style.cssText = "position:absolute;left:0;top:0;width:1280px;height:800px";
  document.body.appendChild(cv);
  C = cv.getContext("2d");
  C.scale(dpr, dpr);
  C.fillStyle = "#000"; C.fillRect(0, 0, 1280, 800);
  draw();
}

// Text. Bitmap faces at integer scale s (one OLED pixel = s x s screen pixels): f13 (6x13 bold,
// the OLED's large face; 1 OLED px between glyphs as on the OLED), f7 (5x7, the OLED's small face).
// mono: B612 Mono for continuous readouts. Returns the end x. align: "l" | "r" | "c".
function txt(font, s, x, y, col, align = "l") {
  C.font = font.css; C.letterSpacing = font.ls + "px"; C.fillStyle = col; C.textBaseline = "alphabetic";
  let w = C.measureText(s).width - font.ls;
  const x0 = align == "r" ? x - w : align == "c" ? x - w / 2 : x;
  C.fillText(s, Math.round(x0), Math.round(y));
  return x0 + w;
}
const tw = (font, s) => { C.font = font.css; C.letterSpacing = font.ls + "px"; return C.measureText(s).width - font.ls; };
const f13 = s => ({css: `${13 * s}px KF13`, ls: s});
const f7 = s => ({css: `${7 * s}px KF7`, ls: 0});   // the 5x7 cell carries its own gap
const mono = (px, w = 700, ls = 0) => ({css: `${w} ${px}px B612M`, ls});
const F7 = f7(2), F13 = f13(2), F13x3 = f13(3), F13x4 = f13(4);

// Geometry: crisp 1 px structure is drawn as filled rects on whole pixels.
const rect = (x, y, w, h, col) => { C.fillStyle = col; C.fillRect(x, y, w, h); };
const hline = (x, y, w, col, t = 1) => rect(x, y, w, t, col);
const vline = (x, y, h, col, t = 1) => rect(x, y, t, h, col);
function frame(x, y, w, h, col, t = 1) { rect(x, y, w, t, col); rect(x, y + h - t, w, t, col); rect(x, y, t, h, col); rect(x + w - t, y, t, h, col); }
// Corner brackets: the bounds of a touch target without a box.
function brackets(x, y, w, h, col, l = 6, t = 1) {
  rect(x, y, l, t, col); rect(x, y, t, l, col); rect(x + w - l, y, l, t, col); rect(x + w - t, y, t, l, col);
  rect(x, y + h - t, l, t, col); rect(x, y + h - l, t, l, col); rect(x + w - l, y + h - t, l, t, col); rect(x + w - t, y + h - l, t, l, col);
}
function dotted(x, y, w, col, period = 4, dot = 2, t = 1) { for (let i = 0; i < w; i += period) rect(x + i, y, Math.min(dot, w - i), t, col); }
function diamond(cx, cy, r, col) { C.fillStyle = col; C.beginPath(); C.moveTo(cx, cy - r); C.lineTo(cx + r, cy); C.lineTo(cx, cy + r); C.lineTo(cx - r, cy); C.closePath(); C.fill(); }
// Inverse-video chip: the OLED's chip() at scale s: text in a filled box (the hand, or a state tag).
function chip(font, s, x, y, col, ink = "#000", pad = 4) {
  const w = tw(font, s);
  const h = font === F7 ? 18 : 30;
  rect(x, y - h + (font === F7 ? 4 : 6), w + 2 * pad, h, col);
  txt(font, s, x + pad, y, ink);
  return x + w + 2 * pad;
}

// ---------------------------------------------------------------- the OLED bar, at scale s
// Same grammar as kern/personalities/step/oled_pages.cpp draw_bar: a dotted rail for the range,
// the fill, a full-height 2-pixel cap at the value, a caret above for the stored (base) value,
// centre notches when bipolar, scene letters on the bar.
function oledBar(x, y, w, s, o) {
  const H = 7 * s;                                   // rows 25..31 of the OLED
  const bx = v => x + Math.round(Math.max(0, Math.min(1, v)) * (w - 2 * s));
  const pos = bx(o.v), mid = bx(.5);
  const ink = o.ink || L6;
  dotted(x, y + 3 * s, w, o.rail || L3, 2 * s, s, s);
  let a = x, b = pos + s;
  if (o.bip) { a = Math.min(pos, mid); b = Math.max(pos, mid) + s; }
  if (b > a) rect(a, y + s, b - a + s, H - 2 * s, o.fill || L4);
  if (o.bip) { rect(mid, y, 2 * s, s, ink); rect(mid, y + H - s, 2 * s, s, ink); }
  rect(pos, y, 2 * s, H, ink);
  if (o.base !== undefined && Math.abs(o.base - o.v) > .01) {
    const c = bx(o.base);
    rect(c - s, y - 2 * s, 4 * s, s, ink); rect(c, y - s, 2 * s, s, ink);
  }
  for (const [letter, sv] of o.scenes || []) {
    const c = bx(sv);
    rect(c - s, y, 5 * s, H, L5);
    txt(f7(s), letter, c, y + H - s, "#000");
  }
}

// ---------------------------------------------------------------- header (56 px)
const TABS = ["PERFORM", "STEP", "SOUND", "MIXER", "NAVIGATE"];
function header(o) {
  // wordmark: the 6x13 face at 3x, like a nameplate
  txt(f13(3), "KERN", 16, 38, L6);
  txt(F7, "DEMO", 106, 38, L4);
  vline(160, 12, 32, L2);
  // mode switch: a touch target with its label, not a pill
  txt(F7, "MODE", 174, 24, L3);
  txt(F13, o.mode, 174, 46, L5);
  vline(300, 12, 32, L2);
  // focus readout: the touched control, as a scale (the OLED card laid out sideways)
  const f = o.focus, fx = 316;
  let tx = txt(F13, f.n, fx, 26, L6) + 10;
  if (f.tag) chip(F7, f.tag, tx, 25, L6);
  txt(F7, f.q, fx, 46, L3);
  txt(mono(34), f.val, fx + 266, 42, L6, "r");
  oledBar(fx + 282, 30, 112, 2, {v: f.v, bip: f.bip, base: f.base});
  txt(F7, f.bip ? "-" : "0", fx + 282, 20, L3); txt(F7, f.bip ? "+" : "127", fx + 394, 20, L3, "r");
  vline(724, 12, 32, L2);
  // launch quantize, bar, beat, tempo, transport, load
  txt(F7, "LAUNCH", 740, 24, L3);
  txt(F13, o.quant || "1 BAR", 740, 46, L5);
  txt(F7, "BAR", 836, 24, L3);
  txt(mono(22), o.bar, 836, 46, L5);
  // beat: four marks beside the label, the current one lit
  for (let i = 0; i < 4; ++i) rect(872 + i * 9, 16, 6, 8, i == o.beat ? L6 : i < o.beat ? L3 : L1);
  txt(mono(34), o.bpm || "124.0", 1060, 44, L6, "r");
  txt(F7, "BPM", 1066, 44, L4);
  // play: a filled triangle when running, in a square target; no colour, no glow
  frame(1112, 8, 56, 40, L3);
  C.fillStyle = L6; C.beginPath(); C.moveTo(1133, 18); C.lineTo(1150, 28); C.lineTo(1133, 38); C.closePath(); C.fill();
  txt(F7, "CPU", 1184, 24, L3); txt(F7, o.cpu || "29%", 1264, 24, L4, "r");
  txt(F7, "XRUN", 1184, 44, L3); txt(F7, "0", 1264, 44, L4, "r");
  hline(0, 56, 1280, L2);
}

// ---------------------------------------------------------------- Q-Link strip (112 px)
// Eight cells in knob order, each the screen twin of its OLED card: name + tag, value, bar.
// title: band text; hand: the band is the hand's (inverse video, as the OLED's held band).
function strip(o) {
  const Y = 688;
  hline(0, Y, 1280, L2);
  if (o.hand) chip(F7, o.title, 16, Y + 19, L6, "#000", 6);
  else { rect(16, Y + 9, 6, 6, o.col); txt(F7, o.title, 30, Y + 19, L5); }
  // bank tabs: text with a 2 px rule under the current one; the band is the touch target
  let x = 1264;
  for (let i = o.banks.length - 1; i >= 0; --i) {
    const n = o.banks[i], w = tw(F7, n), on = i == o.bank;
    txt(F7, n, x, Y + 19, on ? L6 : L3, "r");
    if (on) rect(x - w, Y + 24, w, 2, L6);
    x -= w + 28;
  }
  o.cells.forEach((c, i) => qcell(c, i, 16 + i * 157, Y + 32, o.touch === i));
}
// One Q-Link cell (149 x 74): the screen twin of the knob's OLED card (oled_pages.cpp draw_card):
// name left + knob number right in the header band, the value below, the OLED bar at 2x.
function qcell(c, i, cx, cy, touched) {
  const cw = 149, ch = 74;
  if (touched) frame(cx - 4, cy - 4, cw + 8, ch + 6, L6, 2);              // G9: the touched knob is framed
  // header band; held: the band inverts (the hand), as on the OLED
  if (c.held) rect(cx, cy, cw, 22, touched ? L6 : L4);
  txt(F13, c.n, cx + 4, cy + 19, c.held ? "#000" : touched ? L6 : L5);
  txt(F7, "Q" + (i + 1), cx + cw - 4, cy + 16, c.held ? "#000" : L3, "r");
  // value row: the value large, a chip at the right
  txt(F13, c.val, cx + 4, cy + 47, touched ? L6 : L5);
  if (c.chip) chip(F7, c.chip, cx + cw - tw(F7, c.chip) - 8, cy + 44, c.chipCol || L5);
  if (c.choice) {                                    // choice: pips, the current one tall
    const n = c.choice[1], gap = 6, pw = Math.floor((cw - 8 - (n - 1) * gap) / n);
    for (let k = 0; k < n; ++k) rect(cx + 4 + k * (pw + gap), k == c.choice[0] ? cy + 58 : cy + 66, pw, k == c.choice[0] ? 14 : 4, k == c.choice[0] ? L6 : L3);
  } else oledBar(cx + 4, cy + 58, cw - 8, 2, {v: c.v, bip: c.bip, base: c.base, scenes: c.scenes, ink: touched ? L6 : L5, fill: touched ? L5 : L4});
}
