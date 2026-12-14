// Shared data and builders for the KERN mock screens. Data mirrors the demo (ui/data/demo.cpp).
const PAL = ["#FF7A1A","#FFB000","#F5E50A","#A6E22E","#2BD46B","#1FE0B0","#18D4F0","#3A9BFF",
             "#4A63FF","#7A5CFF","#A64DFF","#D445F0","#FF3DB8","#FF7AA8","#E8C48A","#C8D8E8"];
const TRACKS = [
  {n:"KICK",   m:"BD 909",  c:0,  len:16, lvl:.82, steps:[0,4,8,12,14]},
  {n:"SNARE",  m:"SD NOISE",c:2,  len:16, lvl:.70, steps:[4,12]},
  {n:"CLAP",   m:"CLAP",    c:5,  len:32, lvl:.62, steps:[4,12,20,28,30]},
  {n:"HAT CL", m:"HH METAL",c:1,  len:16, lvl:.55, steps:[0,2,4,6,8,10,11,12,14]},
  {n:"HAT OP", m:"HH METAL",c:9,  len:16, lvl:.50, steps:[2,6,10,14]},
  {n:"PERC",   m:"FM PERC", c:3,  len:12, lvl:.58, steps:[3,7,10]},
  {n:"BASS",   m:"VA MONO", c:4,  len:32, lvl:.76, steps:[0,3,6,8,11,14,16,19,22,24,27,30]},
  {n:"CHORDS", m:"VA POLY", c:14, len:32, lvl:.60, steps:[0,10,16,26]},
];
const BANK2 = [
  {n:"KICK 2",c:8},{n:"RIM",c:7},{n:"SHAKER",c:13},{n:"TOM",c:12},{n:"STAB",c:10},{n:"ARP",c:11},{n:"FX",c:6},{n:"VOX",c:15}];
const PATTERNS = [
  {n:"GROOVE",c:6},{n:"BREAK",c:10},{n:"BUILD",c:1},{n:"DROP",c:12},{n:"VERSE",c:4},{n:"OUTRO",c:7},null,null,
  null,null,null,null,null,null,null,null];

function hex2rgba(h, a) {
  const v = parseInt(h.slice(1), 16);
  return `rgba(${v>>16&255},${v>>8&255},${v&255},${a})`;
}
function el(tag, cls, style, html) {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  if (style) e.style.cssText = style;
  if (html !== undefined) e.innerHTML = html;
  return e;
}
function add(parent, tag, cls, style, html) { const e = el(tag, cls, style, html); parent.appendChild(e); return e; }

// 270-degree arc ring (Q-Link). v 0..1, bip = bipolar from 12 o'clock.
function ring(size, v, col, opt = {}) {
  const r = size / 2 - 5, cx = size / 2, cy = size / 2;
  const a0 = 135, span = 270;
  const pt = a => [cx + r * Math.cos(a * Math.PI / 180), cy + r * Math.sin(a * Math.PI / 180)];
  const arc = (from, to) => {
    const [x0, y0] = pt(from), [x1, y1] = pt(to);
    const large = Math.abs(to - from) > 180 ? 1 : 0;
    const sweep = to > from ? 1 : 0;
    return `M${x0.toFixed(2)},${y0.toFixed(2)} A${r},${r} 0 ${large} ${sweep} ${x1.toFixed(2)},${y1.toFixed(2)}`;
  };
  const from = opt.bip ? 270 : a0, to = a0 + span * v;
  const [tx, ty] = pt(to);
  const w = opt.w || 4;
  let s = `<svg width="${size}" height="${size}" viewBox="0 0 ${size} ${size}">
    <path d="${arc(a0, a0 + span)}" stroke="#262B33" stroke-width="${w}" fill="none" stroke-linecap="round"/>`;
  if (Math.abs(to - from) > 0.5)
    s += `<path d="${arc(Math.min(from,to), Math.max(from,to))}" stroke="${hex2rgba(col,.22)}" stroke-width="${w+6}" fill="none" stroke-linecap="round"/>
          <path d="${arc(Math.min(from,to), Math.max(from,to))}" stroke="${col}" stroke-width="${w}" fill="none" stroke-linecap="round"/>`;
  if (opt.marks) for (const [mv, mc] of opt.marks) {
    const [mx, my] = pt(a0 + span * mv), [ix, iy] = [cx + (r - 9) * Math.cos((a0 + span * mv) * Math.PI / 180), cy + (r - 9) * Math.sin((a0 + span * mv) * Math.PI / 180)];
    s += `<line x1="${mx}" y1="${my}" x2="${ix}" y2="${iy}" stroke="${mc}" stroke-width="2" stroke-linecap="round"/>`;
  }
  s += `<circle cx="${tx}" cy="${ty}" r="${w/2+2.5}" fill="#fff"/>
        <circle cx="${tx}" cy="${ty}" r="${w/2+7}" fill="${hex2rgba(col,.25)}"/>`;
  if (opt.ghost !== undefined) {
    const [gx, gy] = pt(a0 + span * opt.ghost);
    s += `<circle cx="${gx}" cy="${gy}" r="2.5" fill="none" stroke="#9AA3AE" stroke-width="1.2"/>`;
  }
  return s + `</svg>`;
}

const TABS = ["PERFORM","STEP","SOUND","MIXER","NAVIGATE"];
function header(page, opt = {}) {
  const h = add(document.body, "div", "header");
  add(h, "div", "word", "", "KERN");
  add(h, "div", "pill", "left:108px;top:15px;", `<i style="background:${opt.modeCol||'#EEF0F3'};box-shadow:0 0 6px ${opt.modeCol||'#fff'}"></i>${opt.mode||"STEP SEQ"}`);
  const t = add(h, "div", "tabs");
  for (const n of TABS) add(t, "div", "tab" + (n === page ? " on" : ""), "", n);
  const r = add(h, "div", "hdr-r");
  add(r, "div", "pill", "position:relative;color:#FFB020;background:rgba(255,176,32,0.08);box-shadow:inset 0 0 0 1px rgba(255,176,32,0.18)", `<span style="color:#7D8691">Q</span>${opt.quant||"1 BAR"}`);
  add(r, "div", "", "display:flex;flex-direction:column;align-items:flex-end;gap:2px",
      `<div class="lbl" style="font-size:9px">BAR</div><div class="mono" style="font-size:18px;font-weight:700;color:#C9CED5">${opt.bar||"017.3"}</div>`);
  add(r, "div", "dots", "", `<i class="${(opt.beat||2)>=1?'':''}"></i><i></i><i class="on"></i><i></i>`);
  add(r, "div", "", "display:flex;align-items:baseline;gap:6px",
      `<span class="mono" style="font-size:34px;font-weight:700;letter-spacing:-0.02em;text-shadow:0 0 14px rgba(255,255,255,0.18)">124.0</span><span class="lbl" style="font-size:10px">BPM</span>`);
  add(r, "div", "play", "", "<b></b>");
  add(r, "div", "", "display:flex;flex-direction:column;gap:5px;width:54px",
      `<div class="lbl" style="font-size:9px;display:flex;justify-content:space-between"><span>CPU</span><span class="mono" style="color:#9AA3AE">23%</span></div>
       <div style="height:3px;border-radius:2px;background:#20252B"><div style="width:23%;height:3px;border-radius:2px;background:#9AA3AE"></div></div>`);
  return h;
}

// Q-Link strip: cells = [{n, v, val, bip, marks, ghost}], col = ring colour.
function strip(title, col, banks, bankOn, cells, opt = {}) {
  const s = add(document.body, "div", "strip");
  const b = add(s, "div", "band");
  b.innerHTML = `<i style="width:8px;height:8px;border-radius:4px;background:${col};box-shadow:0 0 8px ${col}"></i>
    <span style="font-size:12px;font-weight:700;letter-spacing:0.1em">${title}</span>`;
  const bt = add(b, "div", "bank-tabs");
  banks.forEach((n, i) => add(bt, "span", i === bankOn ? "on" : "", i === bankOn ? `box-shadow:0 2px 0 ${col}` : "", n));
  cells.forEach((c, i) => {
    const x = 16 + i * 157;
    const q = add(s, "div", "qcell" + (opt.touch === i ? " touch" : ""), `left:${x}px;` + (opt.touch !== undefined && opt.touch !== i ? "opacity:.62" : ""));
    q.innerHTML = ring(58, c.v, c.col || col, {bip: c.bip, marks: c.marks, ghost: c.ghost}) +
      `<div class="n">${c.n}</div><div class="v mono">${c.val}</div><div class="q">Q${i+1}</div>`;
    if (opt.touch === i) q.style.boxShadow += `, 0 0 0 1px ${hex2rgba(col,.35)}, 0 0 26px ${hex2rgba(col,.18)}`;
  });
  return s;
}

function stepCell(parent, x, y, w, h, on, col, opt = {}) {
  const c = add(parent, "div", "", `position:absolute;left:${x}px;top:${y}px;width:${w}px;height:${h}px;border-radius:${opt.r||4}px;`);
  if (!on) {
    c.style.background = opt.beat ? "#0E1013" : "#0B0D10";
    c.style.boxShadow = "inset 0 2px 3px rgba(0,0,0,0.65), inset 0 -1px 0 rgba(255,255,255,0.045)";
    if (opt.ghost) c.style.opacity = .55;
    return c;
  }
  const a = opt.ghost ? .32 : 1;
  if (opt.flash) {
    c.style.background = `linear-gradient(180deg, #FFFFFF 0%, ${col} 70%)`;
    c.style.boxShadow = `0 0 14px ${hex2rgba(col,.9)}, 0 0 30px ${hex2rgba(col,.45)}, inset 0 1px 0 rgba(255,255,255,.7)`;
  } else {
    c.style.background = `linear-gradient(180deg, ${hex2rgba(col, .95*a)} 0%, ${hex2rgba(col, .72*a)} 100%)`;
    c.style.boxShadow = `inset 0 1px 0 rgba(255,255,255,${.35*a}), 0 0 10px ${hex2rgba(col, .18*a)}`;
  }
  return c;
}
