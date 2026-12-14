// KERN direction C, "Graphic": shared data, primitives, header and Q-Link strip.
// Data = the demo at bar 8.3 of INTRO (ui/data/demo.cpp), the same moment as impl-01 / impl-02.
const PAL = ["#FF7A1A","#FFB000","#F5E50A","#A6E22E","#2BD46B","#1FE0B0","#18D4F0","#3A9BFF",
             "#4A63FF","#7A5CFF","#A64DFF","#D445F0","#FF3DB8","#FF7AA8","#E8C48A","#C8D8E8"];
const TRACKS = [
  {n:"KICK",   m:"BD 909",   c:0,  len:16, lvl:.82, steps:[0,4,8,12]},
  {n:"SNARE",  m:"SD NOISE", c:2,  len:16, lvl:.70, steps:[4,12]},
  {n:"CLAP",   m:"SNARE",    c:13, len:32, lvl:.62, steps:[28]},
  {n:"HAT CL", m:"HH METAL", c:6,  len:16, lvl:.55, steps:[2,6,10,14]},
  {n:"HAT OP", m:"HH METAL", c:5,  len:16, lvl:.50, steps:[14]},
  {n:"PERC",   m:"FM PERC",  c:10, len:12, lvl:.58, steps:[0,3,7,10]},
  {n:"BASS",   m:"VA MONO",  c:4,  len:32, lvl:.76, steps:[0,3,6,8,11,14,16,19,22,24,27,30], arp:true},
  {n:"CHORDS", m:"VA POLY",  c:9,  len:32, lvl:.60, steps:[0,10,16,26], arp:true},
];
const BANK2 = [1,3,12,14,11,7,8,15];
const PATTERNS = [{n:"INTRO",c:7},{n:"GROOVE",c:6},{n:"BREAK",c:10},{n:"BUILD",c:1},{n:"DROP",c:12},{n:"OUTRO",c:15},null,null];
const G16 = 7 * 16 + 2 * 4 + 2;   // bar 8, beat 3: the global sixteenth

const $ = (p, x, y, w, h, css = "", html = "", cls = "") => {
  const e = document.createElement("div");
  if (cls) e.className = cls;
  e.style.cssText = `left:${x}px;top:${y}px;` + (w != null ? `width:${w}px;` : "") + (h != null ? `height:${h}px;` : "") + css;
  if (html !== "") e.innerHTML = html;
  (p || document.body).appendChild(e);
  return e;
};
const rgba = (h, a) => { const v = parseInt(h.slice(1), 16); return `rgba(${v>>16&255},${v>>8&255},${v&255},${a})`; };
const svg = (p, x, y, w, h, inner) => $(p, x, y, w, h, "", `<svg width="${w}" height="${h}" viewBox="0 0 ${w} ${h}">${inner}</svg>`);
// Pictograms (thick strokes, solid geometry; each is one or two NanoVG paths).
const PICT = {
  play: (c) => `<path d="M0 0 L18 11 L0 22 Z" fill="${c}"/>`,
  lock: (c, s = 8) => `<path d="M${s} 0 L${2*s} ${s} L${s} ${2*s} L0 ${s} Z" fill="${c}"/>`,
  grid: (c) => `<rect x="0" y="0" width="7" height="7" fill="${c}"/><rect x="10" y="0" width="7" height="7" fill="${c}"/><rect x="0" y="10" width="7" height="7" fill="${c}"/><rect x="10" y="10" width="7" height="7" fill="${c}" opacity=".35"/>`,
  arp: (c) => `<path d="M2 16 L9 4 L16 16 L23 4" stroke="${c}" stroke-width="3.5" fill="none" stroke-linejoin="miter"/>`,
  rec: (c) => `<circle cx="8" cy="8" r="8" fill="${c}"/>`,
};

// Track bullet: the track's colour as a square with its number, the transit-line convention.
function bullet(p, x, y, s, num, col, inv) {
  const b = $(p, x, y, s, s, `background:${inv ? "var(--ink)" : col};`);
  $(b, 0, 0, s, s, `color:${inv ? col : "var(--ink)"};font-size:${Math.round(s * .5)}px;`, num, "d flex");
  return b;
}

// Header: 56 px. Fields separated by space, not frames.
function header(o) {
  const h = $(null, 0, 0, 1280, 56, "background:var(--ground)");
  $(h, 20, 13, null, null, "font-size:22px;letter-spacing:.02em", "KERN", "d");
  $(h, 21, 38, null, null, "font-size:11px;color:var(--g2)", o.project || "DEMO", "t");
  // mode: a real button, 120 x 56
  const m = $(h, 132, 0, 128, 56, "background:var(--field)");
  svg(m, 14, 20, 17, 17, PICT.grid("var(--paper)"));
  $(m, 40, 13, null, null, "font-size:11px;color:var(--g2)", "MODE", "t");
  $(m, 40, 27, null, null, "font-size:16px", o.mode, "g");
  // the hand: what the finger or the Q-Link is on right now. Paper field, ink type.
  if (o.hand) {
    const k = $(h, 276, 0, 400, 56, "background:var(--paper);color:var(--ink)");
    $(k, 16, 10, null, null, "font-size:16px", o.hand.n, "tb");
    $(k, 16, 31, null, null, "font-size:12px;color:#4B5160", o.hand.sub, "t");
    $(k, 0, 8, 236, null, "font-size:40px;text-align:right;letter-spacing:-.01em", o.hand.v, "d");
    // linear scale: a thick bar on a hairline, value as a solid run
    const sx = 256, sw = 128;
    $(k, sx, 27, sw, 2, "background:#B9B5AD");
    const v = o.hand.f, bip = o.hand.bip;
    const a = bip ? Math.min(.5, v) : 0, b = bip ? Math.max(.5, v) : v;
    $(k, sx + sw * a, 22, sw * (b - a), 12, "background:var(--ink)");
    if (bip) $(k, sx + sw / 2 - 1, 16, 2, 24, "background:var(--ink)");
    $(k, sx + sw * v - 2, 14, 4, 28, "background:var(--ink)");
  }
  // launch quantize
  $(h, 700, 12, null, null, "font-size:11px;color:var(--g2)", "LAUNCH", "t");
  $(h, 700, 26, null, null, "font-size:18px", o.quant || "1 BAR", "g");
  // bar.beat as big numerals
  $(h, 792, 12, null, null, "font-size:11px;color:var(--g2)", "BAR", "t");
  $(h, 792, 26, null, null, "font-size:22px;color:var(--g1)", o.bar || "8.3", "g");
  // beat squares
  for (let i = 0; i < 4; ++i) $(h, 856 + i * 13, 33, 9, 9, i === 2 ? "background:var(--paper)" : "background:var(--field2)");
  // tempo
  $(h, 916, 6, null, null, "font-size:44px;letter-spacing:-.02em", "124.0", "d");
  $(h, 1080, 30, null, null, "font-size:11px;color:var(--g2)", "BPM", "t");
  // play: 56 x 56, the running state is the solid triangle on paper-grey
  const pl = $(h, 1120, 0, 72, 56, "background:var(--field)");
  svg(pl, 28, 17, 18, 22, PICT.play("var(--paper)"));
  $(h, 1212, 13, null, null, "font-size:11px;color:var(--g2)", "CPU", "t");
  $(h, 1212, 27, null, null, "font-size:13px;color:var(--g2)", o.cpu || "29%", "g");
  return h;
}

// Q-Link strip: 112 px on the plinth. Band (40) + eight 160-px cells in knob order (72).
// cells: [{n, val, f, bip, marks:[[f,'A']], ghost}]; touch: index of the cell under the hand.
function strip(o) {
  const s = $(null, 0, 688, 1280, 112, "background:var(--plinth)");
  // band
  if (o.tag) {
    const tg = $(s, 0, 0, null, 40, "background:var(--paper);color:var(--ink);padding:0 18px 0 16px;display:flex;align-items:center;gap:12px");
    tg.innerHTML = `<svg width="16" height="16">${PICT.lock("var(--ink)")}</svg><span class="tb" style="font-size:14px">${o.tag}</span>`;
    tg.style.position = "absolute";
  } else {
    bullet(s, 16, 8, 24, o.num, o.col);
    $(s, 50, 11, null, null, "font-size:17px", o.title, "g");
  }
  const tabs = ["SOUND", "FILTER / AMP", "FX / SENDS", "TRIG"];
  tabs.forEach((t, i) => {
    const on = i === o.bank, x = 640 + i * 160;
    const f = $(s, x, 0, 158, 40, on ? "background:var(--ground)" : "");
    $(f, 0, 0, 158, 40, `font-size:14px;color:${on ? "var(--paper)" : "var(--g2)"}`, t, "tb flex");
    if (on) $(f, 0, 0, 158, 4, "background:var(--paper)");
  });
  o.cells.forEach((c, i) => {
    const x = i * 160, hand = o.touch === i;
    const f = $(s, x + (i ? 1 : 0), 40, 160 - (i ? 1 : 0), 72, `background:${hand ? "var(--paper)" : "var(--ground)"};color:${hand ? "var(--ink)" : "var(--paper)"}`);
    $(f, 14, 12, null, null, `font-size:13px;color:${hand ? "var(--ink)" : "var(--g1)"}`, c.n, "tb");
    $(f, 0, 9, 146, null, `font-size:12px;text-align:right;color:${hand ? "#6A6E78" : "var(--g3)"}`, i + 1, "n");
    $(f, 13, 28, null, null, `font-size:24px;letter-spacing:-.01em`, c.val, "d");
    // scale: 4-px rail, solid run, 4-px needle; scene marks as letters above the rail
    const rx = 14, rw = 132, ry = 56, v = c.f;
    $(f, rx, ry + 1, rw, 2, `background:${hand ? "#B9B5AD" : "var(--field2)"}`);
    const a = c.bip ? Math.min(.5, v) : 0, b = c.bip ? Math.max(.5, v) : v;
    $(f, rx + rw * a, ry - 1, rw * (b - a), 6, `background:${hand ? "var(--ink)" : "var(--g1)"}`);
    if (c.bip) $(f, rx + rw / 2 - 1, ry - 4, 2, 12, `background:${hand ? "var(--ink)" : "var(--g2)"}`);
    if (c.ghost !== undefined) $(f, rx + rw * c.ghost - 1, ry - 5, 2, 14, `background:${hand ? "#6A6E78" : "var(--g2)"}`);
    for (const [mf, ml] of c.marks || [])
      $(f, rx + rw * mf - 4, ry + 7, 9, null, `font-size:10px;text-align:center;color:${hand ? "#6A6E78" : "var(--g2)"}`, ml, "n");
  });
  return s;
}
