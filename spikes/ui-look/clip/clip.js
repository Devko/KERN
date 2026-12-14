// KERN CLIP mocks: shared data and builders. Loads after ../common.js (PAL, hex2rgba, add, ring).
// Geometry follows kern-ui: header 56, main 632, Q-Link strip 112 (DESIGN.md "Canvas").
const B = document.body;

// ---------- data ----------
// 16 tracks; kind: d = drum note clip, n = melodic note clip, a = audio (sample) clip.
const CT = [
  {n:"KICK",   m:"BD 909",   c:0,  k:"d"}, {n:"SNARE",  m:"SD NOISE", c:2,  k:"d"},
  {n:"HATS",   m:"HH METAL", c:6,  k:"d"}, {n:"LOOP",   m:"SAMPLE",   c:14, k:"a"},
  {n:"BASS",   m:"VA MONO",  c:4,  k:"n"}, {n:"CHORDS", m:"VA POLY",  c:9,  k:"n"},
  {n:"LEAD",   m:"FM",       c:12, k:"n"}, {n:"VOX",    m:"SAMPLE",   c:13, k:"a"},
  {n:"CLAP",   m:"CLAP",     c:5,  k:"d"}, {n:"RIDE",   m:"HH METAL", c:1,  k:"d"},
  {n:"PERC",   m:"FM PERC",  c:3,  k:"d"}, {n:"SUB",    m:"VA MONO",  c:8,  k:"n"},
  {n:"PAD",    m:"WAVETBL",  c:7,  k:"n"}, {n:"ARP",    m:"VA POLY",  c:10, k:"n"},
  {n:"STAB",   m:"FM POLY",  c:11, k:"n"}, {n:"FX",     m:"GRAIN",    c:15, k:"a"},
];
// Scenes carry the STEP pattern identity (name + colour), see clip-from-step.
const SC = [
  {n:"INTRO",c:7},{n:"GROOVE",c:6},{n:"BREAK",c:10},{n:"BUILD",c:1},{n:"DROP",c:12},{n:"DROP 2",c:11},{n:"OUTRO",c:15},null,
  {n:"VERSE",c:4},{n:"HOOK",c:13},{n:"VERSE 2",c:4},{n:"HOOK 2",c:13},{n:"BRIDGE",c:9},{n:"LIFT",c:1},{n:"FINAL",c:12},{n:"END",c:15},
  {n:"AMBIENT",c:5},{n:"RISE",c:3},{n:"PEAK",c:0},null,null,null,null,null,
];
// Which slots hold a clip: one string per scene, one char per track (16).
const HAS = [
  "0010010110000100", "1111110110110000", "0111011001100010", "1110111011110101",
  "1111111111111111", "1111101110111011", "1010010101001001", "0000000000000000",
  "1101110010001100", "1111111111011110", "1101110010001100", "1111111111011110",
  "0011010100001101", "1110111000110011", "1111111111111111", "1010000100001001",
  "0000010100001101", "0110110000011011", "1111111110111111", "0000000000000000",
];
const NAMES = {
  KICK: ["", "FOUR", "", "FOUR+", "PUNCH", "PUNCH", "SOFT"], SNARE: ["", "BACK", "ROLL", "ROLL 2", "BACK", "GHOST", ""],
  HATS: ["TICK", "16THS", "OPEN", "16THS", "DRIVE", "DRIVE", "TICK"], LOOP: ["", "AMEN", "AMEN /2", "", "AMEN", "THINK", ""],
  BASS: ["", "ROOT", "", "OCTAVES", "WOBBLE", "WOBBLE 2", ""], CHORDS: ["MIN 7", "MIN 7", "SUS", "RISE", "STAB", "", "MIN 7"],
  LEAD: ["", "", "HOOK", "HOOK", "HOOK B", "HOOK B", ""], VOX: ["BREATH", "CHOP", "", "", "SHOUT", "CHOP 2", "BREATH"],
};
const LENS = [8, 4, 2, 2, 4, 4, 8, 4];
function clipOf(t, s) {
  if (!SC[s] || HAS[s][t] !== "1") return null;
  const tr = CT[t], names = NAMES[tr.n];
  const n = (names && names[s]) || (tr.n.slice(0, 4) + " " + (s + 1));
  const len = tr.k === "a" ? (s === 0 || s === 6 ? 4 : 2) : (tr.k === "d" ? (s % 3 === 0 ? 2 : 1) : LENS[s % 8]);
  return {n, len, c: tr.c, k: tr.k, t, s};
}

function rng(seed) { return () => { seed |= 0; seed = seed + 0x6D2B79F5 | 0; let x = Math.imul(seed ^ seed >>> 15, 1 | seed);
  x = x + Math.imul(x ^ x >>> 7, 61 | x) ^ x; return ((x ^ x >>> 14) >>> 0) / 4294967296; }; }

// ---------- header (as kern-ui round 2) ----------
// opt: mode, pads, modeTone ("hand" | "amber" | "rec"), tab, quant, qCount, qFill, bar, beat, rec
const CTABS = ["SESSION", "EDIT", "SOUND", "MIXER", "ARRANGE"];
function cheader(opt = {}) {
  const h = add(B, "div", "header");
  if (opt.rec) add(B, "div", "", "position:absolute;left:0;top:0;width:1280px;height:3px;background:#FF2D2D;box-shadow:0 0 14px rgba(255,45,45,.8)");
  add(h, "div", "", "position:absolute;left:24px;top:14px;font-weight:700;font-size:15px;letter-spacing:.42em", "KERN");
  add(h, "div", "", "position:absolute;left:25px;top:33px;font-weight:700;font-size:9px;letter-spacing:.24em;color:#5E6772", "CLIP");
  // two-line mode pill
  const rec = opt.modeTone === "rec", amb = opt.modeTone === "amber", hand = opt.modeTone === "hand";
  const pill = add(h, "div", "", `position:absolute;left:108px;top:8px;height:40px;border-radius:12px;padding:0 16px 0 12px;display:flex;flex-direction:column;justify-content:center;gap:3px;` +
    (rec ? "background:linear-gradient(#3A1418,#2A0F12);box-shadow:inset 0 0 0 1px rgba(255,45,45,.55), 0 0 18px rgba(255,45,45,.25)"
     : amb ? "background:rgba(255,176,32,.08);box-shadow:inset 0 0 0 1px rgba(255,176,32,.45)"
     : hand ? "background:rgba(255,255,255,.10);box-shadow:inset 0 0 0 1px rgba(255,255,255,.35), 0 0 14px rgba(255,255,255,.12)"
     : "background:rgba(255,255,255,.05);box-shadow:inset 0 0 0 1px rgba(255,255,255,.06)"));
  const dot = rec ? "#FF2D2D" : amb ? "#FFB020" : "#EEF0F3";
  add(pill, "div", "", `display:flex;align-items:center;gap:8px;font-size:13px;font-weight:700;letter-spacing:.14em;color:${rec ? "#FFD8D8" : amb ? "#FFB020" : "#EEF0F3"}`,
    `<i style="width:7px;height:7px;border-radius:4px;background:${dot};box-shadow:0 0 8px ${dot}"></i>${opt.mode || "CLIP"}` +
    (opt.modeRight ? `<span class="mono" style="margin-left:6px;letter-spacing:0">${opt.modeRight}</span>` : ""));
  add(pill, "div", "", `padding-left:15px;font-size:9px;font-weight:700;letter-spacing:.14em;color:${rec ? "#FF8A8A" : amb ? "#B98428" : "#7D8691"}`, opt.pads || "LAUNCH CLIPS");
  // tabs
  const t = add(h, "div", "", "position:absolute;left:300px;top:12px;height:32px;display:flex;gap:4px");
  for (const n of CTABS) add(t, "div", "tab" + (n === (opt.tab || "SESSION") ? " on" : ""), "", n);
  // launch quantize chip, with amber count and fill towards the line
  const q = add(h, "div", "", `position:absolute;left:742px;top:15px;height:26px;border-radius:13px;padding:0 12px;display:flex;align-items:center;gap:6px;font-size:11px;font-weight:700;letter-spacing:.1em;color:#FFB020;` +
    `background:rgba(255,176,32,${opt.qCount ? .14 : .07});box-shadow:inset 0 0 0 1px rgba(255,176,32,${opt.qCount ? .5 : .2})${opt.qCount ? ",0 0 16px rgba(255,176,32,.25)" : ""}`,
    `<span class="mono" style="color:#7D8691">Q</span><span class="mono">${opt.quant || "1 BAR"}</span>`);
  if (opt.qCount) {
    add(q, "div", "mono", "position:absolute;right:-7px;top:-8px;width:19px;height:19px;border-radius:10px;background:#FFB020;color:#140C00;font-size:11px;font-weight:700;display:flex;align-items:center;justify-content:center;box-shadow:0 0 10px rgba(255,176,32,.7)", opt.qCount);
    add(q, "div", "", `position:absolute;left:12px;bottom:4px;width:${(q.offsetWidth - 24) * (opt.qFill || .5)}px;height:2px;border-radius:1px;background:#FFB020;box-shadow:0 0 6px #FFB020`);
  }
  add(h, "div", "", "position:absolute;left:846px;top:9px;display:flex;flex-direction:column;align-items:flex-end;gap:1px",
      `<div class="lbl" style="font-size:9px">BAR</div><div class="mono" style="font-size:18px;font-weight:700;color:#C9CED5">${opt.bar || "017.3"}</div>`);
  const d = add(h, "div", "", "position:absolute;left:916px;top:25px;display:flex;gap:7px");
  for (let i = 0; i < 4; ++i) add(d, "i", "", `width:6px;height:6px;border-radius:3px;background:${i === (opt.beat ?? 2) ? "#fff" : "#3A414A"};${i === (opt.beat ?? 2) ? "box-shadow:0 0 8px rgba(255,255,255,.8)" : ""}`);
  add(h, "div", "", "position:absolute;left:982px;top:6px;display:flex;align-items:baseline;gap:6px",
      `<span class="mono" style="font-size:34px;font-weight:700;letter-spacing:-0.02em;text-shadow:0 0 14px rgba(255,255,255,.18)">124.0</span><span class="lbl" style="font-size:9px">BPM</span>`);
  const p = add(h, "div", "play", `position:absolute;left:1124px;top:10px;${opt.rec ? "background:linear-gradient(#3A1418,#2A0F12);box-shadow:inset 0 0 0 2px #FF2D2D, 0 0 18px rgba(255,45,45,.35)" : ""}`, `<b${opt.rec ? ' style="border-left-color:#FF5A5A;filter:drop-shadow(0 0 6px rgba(255,45,45,.8))"' : ""}></b>`);
  if (opt.rec) add(p, "div", "", "position:absolute;right:-3px;top:-3px;width:9px;height:9px;border-radius:5px;background:#FF2D2D;box-shadow:0 0 8px #FF2D2D");
  add(h, "div", "", "position:absolute;left:1186px;top:12px;width:64px;display:flex;flex-direction:column;gap:5px",
      `<div class="lbl" style="font-size:9px;display:flex;justify-content:space-between"><span>CPU</span><span class="mono" style="color:#9AA3AE">${opt.cpu || "26%"}</span></div>
       <div style="height:3px;border-radius:2px;background:#20252B"><div style="width:${opt.cpu ? parseInt(opt.cpu) : 26}%;height:3px;border-radius:2px;background:#9AA3AE"></div></div>`);
  return h;
}

// ---------- Q-Link strip with the next-action band ----------
// opt: title, col, banks, bankOn, cells [{n,v,val,bip,col,ghost}], touch, held (inverted name chips),
//      prompt {pill, tone: hand|rec|amber|scene, col, text, ctx}
function cstrip(opt) {
  const s = add(B, "div", "strip");
  const b = add(s, "div", "band", "left:16px;right:16px;top:2px;height:24px");
  if (opt.prompt) {
    const pr = opt.prompt;
    const bg = pr.tone === "rec" ? "#FF2D2D" : pr.tone === "amber" ? "#FFB020" : pr.tone === "scene" ? pr.col : "#F2F4F6";
    const fg = pr.tone === "rec" ? "#fff" : "#0A0C0F";
    add(b, "div", "", `height:20px;padding:0 11px;border-radius:10px;background:${bg};color:${fg};font-size:11px;font-weight:700;letter-spacing:.16em;display:flex;align-items:center;box-shadow:0 0 14px ${hex2rgba(pr.tone === "rec" ? "#FF2D2D" : pr.tone === "amber" ? "#FFB020" : "#FFFFFF", .3)}`, pr.pill);
    add(b, "div", "", "font-size:14px;font-weight:600;color:#EEF0F3", pr.text);
    if (pr.ctx) add(b, "div", "", "font-size:11px;font-weight:700;letter-spacing:.12em;color:#5E6772;margin-left:6px", pr.ctx);
  } else {
    add(b, "i", "", `width:8px;height:8px;border-radius:4px;background:${opt.col};box-shadow:0 0 8px ${opt.col}`);
    add(b, "div", "", "font-size:12px;font-weight:700;letter-spacing:.12em", opt.title);
  }
  const bt = add(b, "div", "bank-tabs", "top:4px");
  (opt.banks || []).forEach((n, i) => add(bt, "span", i === opt.bankOn ? "on" : "", i === opt.bankOn ? `box-shadow:0 2px 0 ${opt.col}` : "", n));
  opt.cells.forEach((c, i) => {
    const x = 16 + i * 157, touched = opt.touch === i;
    const q = add(s, "div", "qcell" + (touched ? " touch" : ""), `left:${x}px;${touched ? "top:23px;" : ""}` + (opt.touch !== undefined && !touched ? "opacity:.62;" : ""));
    if (c.empty) { add(q, "div", "", "position:absolute;left:66px;top:38px;width:16px;height:2px;border-radius:1px;background:#262B33"); return; }
    q.innerHTML = ring(58, c.v, c.col || opt.col, {bip: c.bip, ghost: c.ghost, marks: c.marks});
    const nm = opt.held
      ? `<div style="position:absolute;left:72px;top:12px;height:17px;padding:0 5px;border-radius:5px;background:#F2F4F6;color:#0A0C0F;font-size:9.5px;white-space:nowrap;font-weight:700;letter-spacing:.1em;display:flex;align-items:center">${c.n}</div>`
      : `<div class="n">${c.n}</div>`;
    q.innerHTML += nm + `<div class="v mono" style="white-space:nowrap;font-size:${c.val.length > 5 ? 18 : 22}px;top:${c.val.length > 5 ? 36 : 33}px">${c.val}</div><div class="q" style="top:auto;bottom:6px">Q${i + 1}</div>`;
    if (c.sub) add(q, "div", "", "position:absolute;left:76px;top:60px;font-size:9px;font-weight:700;letter-spacing:.1em;color:#5E6772", c.sub);
    if (touched) q.style.boxShadow += `, 0 0 0 1px ${hex2rgba(opt.col, .45)}, 0 0 26px ${hex2rgba(opt.col, .2)}`;
  });
  return s;
}

// ---------- clip thumbnails ----------
function thumb(cl, w, h, opt = {}) {
  const col = PAL[cl.c], r = rng(cl.t * 97 + cl.s * 13 + 5);
  const a = opt.alpha ?? .5;
  const fill = opt.dark ? `rgba(0,0,0,${a})` : hex2rgba(col, a);
  let s = `<svg width="${w}" height="${h}" viewBox="0 0 ${w} ${h}" style="position:absolute;left:0;top:0;overflow:visible">`;
  const steps = 16 * Math.min(cl.len, 2), sw = w / steps;
  const ph = opt.ph; // playhead 0..1
  if (cl.k === "d") {
    for (let i = 0; i < steps; ++i) {
      const on = (i % 4 === 0 && cl.t === 0) || (cl.t === 1 && i % 8 === 4) || (cl.t === 2 && (i % 2 === 0 || r() < .3)) || (cl.t > 2 && r() < .35) || (cl.t < 3 && r() < .12);
      const x = i * sw + sw * .18, bw = Math.max(1.6, sw * .64);
      if (!on) { s += `<rect x="${x}" y="${h - 2}" width="${bw}" height="2" rx="1" fill="rgba(255,255,255,${i % 4 ? .04 : .08})"/>`; continue; }
      const hot = ph !== undefined && Math.abs(i / steps - ph) < 1 / steps && !opt.dark;
      const hh = i % 4 === 0 ? h : h * (.55 + r() * .3);
      s += `<rect x="${x}" y="${h - hh}" width="${bw}" height="${hh}" rx="1" fill="${hot ? "#fff" : fill}" ${hot ? `style="filter:drop-shadow(0 0 3px ${col})"` : ""}/>`;
    }
  } else if (cl.k === "n") {
    let p = .5, x = 0;
    while (x < w - 2) {
      const len = (r() < .5 ? 1 : r() < .6 ? 2 : 4) * sw * (cl.t === 5 ? 3 : 1);
      if (r() < (cl.t === 5 ? .15 : .25)) { x += sw * 2; continue; }
      p = Math.max(.08, Math.min(.92, p + (r() - .5) * .5));
      const y = (1 - p) * (h - 3);
      const n = cl.t === 5 ? 3 : 1;
      for (let k = 0; k < n; ++k) {
        const yy = Math.max(0, y - k * 4.5);
        const hot = ph !== undefined && ph * w >= x && ph * w < x + len && !opt.dark;
        s += `<rect x="${x}" y="${yy}" width="${Math.max(2, len - 1.5)}" height="3" rx="1.2" fill="${hot ? "#fff" : fill}" ${hot ? `style="filter:drop-shadow(0 0 3px ${col})"` : ""}/>`;
      }
      x += len + (r() < .3 ? sw : 0);
    }
  } else {
    // audio: a mirrored waveform envelope
    const N = Math.floor(w / 2);
    let d = `M0,${h / 2}`, d2 = "";
    const amp = [];
    for (let i = 0; i < N; ++i) {
      const beat = (i / N * cl.len * 4) % 1;
      const env = Math.exp(-beat * 5) * .85 + .15;
      amp.push(Math.min(1, env * (.45 + r() * .55)) * (cl.t === 7 ? (.4 + .6 * Math.abs(Math.sin(i / N * 9))) : 1));
    }
    amp.forEach((v, i) => { d += ` L${i * 2},${h / 2 - v * h / 2}`; });
    for (let i = N - 1; i >= 0; --i) d2 += ` L${i * 2},${h / 2 + amp[i] * h / 2}`;
    s += `<path d="${d}${d2} Z" fill="${fill}"/>`;
  }
  return s + "</svg>";
}

// ---------- the matrix ----------
// Geometry for an 8 x 8 window.
const G = { x0: 16, cw: 126, cg: 8, hy: 64, hh: 46, y0: 118, rh: 58, rg: 6, ay: 632, ah: 48, sx: 1092, sw: 172 };
const colX = i => G.x0 + i * (G.cw + G.cg);
const rowY = j => G.y0 + j * (G.rh + G.rg);

// state per cell key "t,s": play (0..1 progress), queued {n:beats}, stopping {n}, rec {bars}, held, sel, armed (track)
function matrix(st) {
  const tb = st.tbank || 0, sb = st.sbank || 0;
  const playing = {}; // track -> scene playing
  for (const k in st.cells) if (st.cells[k].play !== undefined || st.cells[k].stopping || st.cells[k].rec) playing[k.split(",")[0]] = +k.split(",")[1];
  // track headers
  for (let i = 0; i < 8; ++i) {
    const t = tb * 8 + i, tr = CT[t], col = PAL[tr.c], x = colX(i);
    const muted = (st.muted || []).includes(t), solo = (st.solo || []).includes(t), armed = (st.armed || []).includes(t), sel = st.selTrack === t;
    const live = playing[t] !== undefined && !muted;
    const hd = add(B, "div", "", `position:absolute;left:${x}px;top:${G.hy}px;width:${G.cw}px;height:${G.hh}px;border-radius:10px;` +
      (sel ? "background:linear-gradient(#1C2127,#15181D);box-shadow:inset 0 0 0 1.5px rgba(255,255,255,.34), 0 6px 14px rgba(0,0,0,.45)" : "background:linear-gradient(#15191E,#111418);box-shadow:inset 0 1px 0 rgba(255,255,255,.05), 0 6px 14px rgba(0,0,0,.45)") +
      (muted ? ";opacity:.5" : ""));
    add(hd, "div", "", `position:absolute;left:10px;right:10px;top:0;height:3px;border-radius:0 0 2px 2px;background:${col};` + (live ? `box-shadow:0 0 10px ${col},0 0 22px ${hex2rgba(col, .5)}` : "opacity:.55"));
    add(hd, "div", "mono", `position:absolute;left:10px;top:10px;font-size:10px;font-weight:700;color:${sel ? "#C9CED5" : "#4C545E"}`, t + 1);
    add(hd, "div", "", `position:absolute;left:28px;top:8px;font-size:15px;font-weight:700;letter-spacing:.02em;color:${sel ? "#fff" : "#E3E6EA"}`, tr.n);
    add(hd, "div", "lbl", `position:absolute;left:28px;top:28px;font-size:9px;color:#5E6772`, tr.m);
    // state badges M S R
    let bx = G.cw - 16;
    const badge = (l, bg, fg, glow) => { bx -= 17; add(hd, "div", "", `position:absolute;left:${bx}px;top:9px;width:15px;height:15px;border-radius:4px;background:${bg};color:${fg};font-size:9px;font-weight:700;display:flex;align-items:center;justify-content:center;${glow || ""}`, l); };
    if (armed) badge("●", "rgba(255,45,45,.16)", "#FF3B3B", "box-shadow:inset 0 0 0 1px rgba(255,45,45,.6)");
    if (solo) badge("S", "#E8EBEF", "#0A0C0F", "box-shadow:0 0 8px rgba(255,255,255,.35)");
    if (muted) badge("M", "#E8EBEF", "#0A0C0F", "");
    if ((st.pendMute || []).includes(t)) badge("M", "transparent", "#FFB020", "box-shadow:inset 0 0 0 1.5px #FFB020, 0 0 8px rgba(255,176,32,.4)");
    // meter: vertical, at the right edge (as on the PERFORM lanes)
    const lv = live ? (st.levels ? st.levels[i] : .6) : 0;
    add(hd, "div", "", `position:absolute;right:8px;top:10px;width:4px;height:28px;border-radius:2px;background:#0B0D10`);
    if (lv) add(hd, "div", "", `position:absolute;right:8px;top:${10 + 28 * (1 - lv)}px;width:4px;height:${28 * lv}px;border-radius:2px;background:linear-gradient(${col},${hex2rgba(col, .5)});box-shadow:0 0 6px ${hex2rgba(col, .6)}`);
    if (sel) add(B, "div", "", `position:absolute;left:${x + 8}px;top:${G.hy + G.hh - 1}px;height:14px;padding:0 6px;border-radius:0 0 5px 5px;background:rgba(242,244,246,.9);color:#0A0C0F;font-size:8px;font-weight:700;letter-spacing:.14em;display:flex;align-items:center;z-index:3`, "SELECTED");
  }
  // cells
  for (let j = 0; j < 8; ++j) for (let i = 0; i < 8; ++i) {
    const t = tb * 8 + i, s = sb * 8 + j;
    const cs = st.cells[`${t},${s}`] || {};
    const cl = cs.rec ? {n: cs.name || "NEW", len: cs.bars, c: CT[t].c, k: CT[t].k, t, s} : clipOf(t, s);
    const muted = (st.muted || []).includes(t), armed = (st.armed || []).includes(t);
    cell(colX(i), rowY(j), cl, cs, {muted, armed, scenePend: st.scenePend === s});
  }
  // scene column (mirrors LAUNCH 1-8)
  add(B, "div", "lbl", `position:absolute;left:${G.sx + 4}px;top:${G.hy + 6}px;font-size:10px`, "SCENES");
  add(B, "div", "", `position:absolute;left:${G.sx + 4}px;top:${G.hy + 22}px;font-size:12px;font-weight:700;color:#9AA3AE;letter-spacing:.04em`,
    `<span style="color:#5E6772;font-size:9px;letter-spacing:.14em">PADS</span> <span class="mono" style="color:#C9CED5">T${tb * 8 + 1}–${tb * 8 + 8}</span> <span style="color:#3A414A">·</span> <span class="mono" style="color:#C9CED5">S${sb * 8 + 1}–${sb * 8 + 8}</span>`);
  for (let j = 0; j < 8; ++j) {
    const s = sb * 8 + j, sc = SC[s], y = rowY(j);
    const isPlay = st.scenePlay === s, isPend = st.scenePend === s, isHeld = st.sceneHeld === s;
    const d = add(B, "div", "", `position:absolute;left:${G.sx}px;top:${y}px;width:${G.sw}px;height:${G.rh}px;border-radius:10px;overflow:hidden;`);
    if (!sc) { d.style.boxShadow = "inset 0 0 0 1px rgba(255,255,255,.05)"; }
    else if (isPlay) { const c = PAL[sc.c]; d.style.background = `linear-gradient(90deg, ${hex2rgba(c, .30)}, ${hex2rgba(c, .10)} 70%), linear-gradient(#1A1E24,#14171B)`; d.style.boxShadow = `inset 0 1px 0 rgba(255,255,255,.1), 0 0 18px ${hex2rgba(c, .25)}, inset 0 0 0 1px ${hex2rgba(c, .45)}`; }
    else if (isPend) { d.style.background = "linear-gradient(#211A0E,#18140C)"; d.style.boxShadow = "inset 0 0 0 2px #FFB020, 0 0 18px rgba(255,176,32,.35)"; }
    else { d.style.background = "linear-gradient(#15191E,#111418)"; d.style.boxShadow = "inset 0 1px 0 rgba(255,255,255,.05), 0 6px 14px rgba(0,0,0,.4)"; }
    if (isHeld) d.style.boxShadow = "inset 0 0 0 2px #fff, 0 0 18px rgba(255,255,255,.3)";
    // LAUNCH key cap
    const capOn = isPlay || isPend;
    add(d, "div", "mono", `position:absolute;left:8px;top:${(G.rh - 30) / 2}px;width:30px;height:30px;border-radius:8px;display:flex;align-items:center;justify-content:center;font-size:13px;font-weight:700;` +
      (isPend ? "background:#FFB020;color:#140C00;box-shadow:0 0 12px rgba(255,176,32,.6)"
       : isPlay ? `background:${PAL[sc.c]};color:#0A0C0F;box-shadow:0 0 12px ${hex2rgba(PAL[sc.c], .6)}`
       : sc ? "background:linear-gradient(#23282F,#1B1F25);color:#9AA3AE;box-shadow:inset 0 1px 0 rgba(255,255,255,.1), 0 3px 8px rgba(0,0,0,.5)"
       : "color:#3A414A;box-shadow:inset 0 0 0 1px rgba(255,255,255,.06)"), String(s + 1));
    if (!sc) { add(d, "div", "lbl", "position:absolute;left:50px;top:22px;font-size:10px;color:#3A414A", "EMPTY"); continue; }
    add(d, "div", "", `position:absolute;left:50px;top:10px;font-size:15px;font-weight:700;letter-spacing:.02em;color:${capOn ? "#fff" : "#C9CED5"}`, sc.n);
    const nClips = HAS[s].slice(tb * 8, tb * 8 + 8).split("").filter(c => c === "1").length;
    let sub = `${nClips} CLIPS`;
    if (isPlay) sub = "▶ PLAYING";
    if (isPend) sub = st.scenePendText || "QUEUED";
    add(d, "div", "lbl", `position:absolute;left:50px;top:32px;font-size:9px;color:${isPend ? "#FFB020" : isPlay ? hex2rgba(PAL[sc.c], .95) : "#5E6772"}`, sub);
    if (!isPend) add(d, "div", "", `position:absolute;left:50px;bottom:6px;width:28px;height:2px;border-radius:1px;background:${PAL[sc.c]};opacity:${isPlay ? 1 : .6}`);
    if (isPend && st.scenePendN) countRing(d, G.sw - 40, (G.rh - 32) / 2, 32, st.scenePendN, st.scenePendOf || 4, st.scenePendFrac ?? .5);
  }
  // assign row: the 8 buttons below the pads
  for (let i = 0; i < 8; ++i) {
    const t = tb * 8 + i, x = colX(i), fn = st.assign || "CLIP STOP";
    const pl = playing[t] !== undefined, stopping = Object.keys(st.cells).some(k => k.startsWith(t + ",") && st.cells[k].stopping);
    const muted = (st.muted || []).includes(t), solo = (st.solo || []).includes(t), armed = (st.armed || []).includes(t);
    let on = false, label = "", tone = "#fff";
    if (fn === "CLIP STOP") { on = pl; label = stopping ? "STOPS" : pl ? "STOP" : "—"; tone = stopping ? "#FFB020" : "#fff"; }
    if (fn === "MUTE") { on = muted; label = muted ? "MUTED" : "MUTE"; }
    if (fn === "SOLO") { on = solo; label = "SOLO"; }
    if (fn === "REC ARM") { on = armed; label = armed ? "ARMED" : "ARM"; tone = "#FF2D2D"; }
    const k = add(B, "div", "", `position:absolute;left:${x}px;top:${G.ay}px;width:${G.cw}px;height:${G.ah}px;border-radius:10px;display:flex;align-items:center;gap:9px;padding-left:12px;` +
      (stopping ? "background:linear-gradient(#211A0E,#18140C);box-shadow:inset 0 0 0 1.5px #FFB020, 0 0 12px rgba(255,176,32,.3)"
       : on ? "background:linear-gradient(#22272E,#1B1F25);box-shadow:inset 0 1px 0 rgba(255,255,255,.12), 0 6px 14px rgba(0,0,0,.5)"
       : "background:linear-gradient(#121519,#0F1215);box-shadow:inset 0 1px 0 rgba(255,255,255,.04), 0 4px 10px rgba(0,0,0,.4)"));
    if (fn === "CLIP STOP") add(k, "div", "", `width:11px;height:11px;border-radius:2px;background:${stopping ? "#FFB020" : on ? "#EEF0F3" : "#2A3037"};${on ? `box-shadow:0 0 8px ${hex2rgba(tone, .6)}` : ""}`);
    else add(k, "div", "", `width:9px;height:9px;border-radius:5px;background:${on ? tone : "#2A3037"};${on ? `box-shadow:0 0 8px ${tone}` : ""}`);
    add(k, "div", "", `font-size:11px;font-weight:700;letter-spacing:.14em;color:${stopping ? "#FFB020" : on ? "#EEF0F3" : "#4C545E"}`, label);
    if (stopping && st.stopN) add(k, "div", "mono", "margin-left:auto;margin-right:12px;font-size:12px;font-weight:700;color:#FFB020", st.stopN);
  }
  // assign function selector (the four buttons MUTE, SOLO, REC ARM, CLIP STOP)
  const af = add(B, "div", "", `position:absolute;left:${G.sx}px;top:${G.ay}px;width:${G.sw}px;height:${G.ah}px;border-radius:10px;background:#0D0F12;box-shadow:inset 0 2px 5px rgba(0,0,0,.6)`);
  add(af, "div", "lbl", "position:absolute;left:10px;top:7px;font-size:8px;color:#5E6772", "TRACK ROW");
  ["CLIP STOP", "MUTE", "SOLO", "REC ARM"].forEach((n, k) => {
    const on = n === (st.assign || "CLIP STOP");
    add(af, "div", "", `position:absolute;left:${10 + (k % 2) * 80}px;top:${19 + Math.floor(k / 2) * 14}px;font-size:9px;font-weight:700;letter-spacing:.1em;color:${on ? (n === "REC ARM" ? "#FF5A5A" : "#fff") : "#3A414A"}`, (on ? "▸ " : "") + n);
  });
}

// countdown ring: n beats left of `of`, current segment draining by frac
function countRing(parent, x, y, S, n, of, frac, label) {
  const cx = S / 2, r = S / 2 - 4;
  let svg = `<svg width="${S}" height="${S}" style="position:absolute;left:${x}px;top:${y}px;overflow:visible">`;
  for (let i = 0; i < of; ++i) {
    const a0 = -90 + i * 360 / of + 6, a1 = -90 + (i + 1) * 360 / of - 6;
    const p = a => [cx + r * Math.cos(a * Math.PI / 180), cx + r * Math.sin(a * Math.PI / 180)];
    const [x0, y0] = p(a0), [x1, y1] = p(a1);
    const lit = i >= of - n, cur = i === of - n;
    svg += `<path d="M${x0},${y0} A${r},${r} 0 0 1 ${x1},${y1}" stroke="${lit ? "#FFB020" : "#2A2F36"}" stroke-width="3.5" stroke-linecap="round" fill="none" opacity="${cur ? .4 : 1}"/>`;
    if (cur) { const am = a0 + (a1 - a0) * frac, [xm, ym] = p(am); svg += `<path d="M${xm},${ym} A${r},${r} 0 0 1 ${x1},${y1}" stroke="#FFB020" stroke-width="3.5" stroke-linecap="round" fill="none" style="filter:drop-shadow(0 0 3px rgba(255,176,32,.9))"/>`; }
  }
  svg += `</svg>`;
  parent.insertAdjacentHTML("beforeend", svg);
  add(parent, "div", "mono", `position:absolute;left:${x}px;top:${y + S / 2 - 9}px;width:${S}px;text-align:center;font-size:${S > 30 ? 15 : 13}px;font-weight:700;color:#FFB020;line-height:18px`, n);
  if (label) add(parent, "div", "lbl", `position:absolute;left:${x - 10}px;top:${y + S + 2}px;width:${S + 20}px;text-align:center;font-size:8px;color:#B98428`, label);
}

// one clip slot
function cell(x, y, cl, cs, ctx) {
  const W = G.cw, H = G.rh;
  const d = add(B, "div", "", `position:absolute;left:${x}px;top:${y}px;width:${W}px;height:${H}px;border-radius:9px;overflow:hidden;`);
  if (!cl) { // empty slot: recess
    d.style.background = "#0A0C0F";
    d.style.boxShadow = "inset 0 2px 5px rgba(0,0,0,.7), inset 0 -1px 0 rgba(255,255,255,.035)";
    if (ctx.armed) add(d, "div", "", `position:absolute;left:${W / 2 - 6}px;top:${H / 2 - 6}px;width:12px;height:12px;border-radius:6px;box-shadow:inset 0 0 0 1.5px rgba(255,45,45,.55)`);
    else add(d, "div", "", `position:absolute;left:${W / 2 - 6}px;top:${H / 2 - 1}px;width:12px;height:2px;border-radius:1px;background:#1B1F25`);
    if (ctx.scenePend) { d.style.boxShadow += ", inset 0 0 0 1px rgba(255,176,32,.25)"; }
    return d;
  }
  const col = PAL[cl.c];
  const play = cs.play !== undefined, q = cs.queued, stop = cs.stopping, rec = cs.rec, held = cs.held, sel = cs.sel;
  const dim = ctx.muted ? .45 : 1;
  if (rec) {
    d.style.background = "linear-gradient(180deg, #3A1216, #24090C)";
    d.style.boxShadow = "inset 0 0 0 2px #FF2D2D, 0 0 18px rgba(255,45,45,.35)";
  } else if (play) {
    const p = cs.play;
    d.style.background = `linear-gradient(90deg, ${hex2rgba(col, .42 * dim)} 0%, ${hex2rgba(col, .34 * dim)} ${p * 100}%, ${hex2rgba(col, .16 * dim)} ${p * 100}%, ${hex2rgba(col, .12 * dim)} 100%), #111418`;
    d.style.boxShadow = `inset 0 1px 0 ${hex2rgba(col, .5)}, inset 0 0 0 1px ${hex2rgba(col, .38 * dim)}, 0 0 22px ${hex2rgba(col, .28 * dim)}`;
  } else {
    d.style.background = "linear-gradient(180deg, #181C21, #131619)";
    d.style.boxShadow = "inset 0 1px 0 rgba(255,255,255,.06), 0 6px 12px rgba(0,0,0,.4)";
  }
  if (q) d.style.boxShadow = `inset 0 0 0 2px #FFB020, 0 0 16px rgba(255,176,32,.4)`;
  if (stop && !rec) d.style.boxShadow += `, inset 0 0 0 2px #FFB020`;
  if (sel) d.style.boxShadow += ", inset 0 0 0 1.5px rgba(255,255,255,.5)";
  if (held) { d.style.boxShadow = `inset 0 0 0 2px #fff, 0 0 22px rgba(255,255,255,.35), 0 14px 26px rgba(0,0,0,.7)`; d.style.transform = "translateY(-3px)"; d.style.zIndex = 4; }
  if (ctx.muted && !rec) d.style.opacity = .55;
  // hue edge
  if (!rec) add(d, "div", "", `position:absolute;left:0;top:9px;width:3px;height:${H - 18}px;border-radius:0 2px 2px 0;background:${col};` + (play ? `box-shadow:0 0 8px ${col}` : `opacity:.8`));
  // name and length / position
  add(d, "div", "", `position:absolute;left:11px;top:6px;font-size:14px;font-weight:700;letter-spacing:.02em;color:${rec ? "#FFE3E3" : play ? "#fff" : "#C9CED5"};white-space:nowrap`, cl.n);
  let right = `${cl.len}<span style="font-size:8px;margin-left:1px">B</span>`;
  if (play && !stop) { const pos = cs.play * cl.len; right = `${Math.floor(pos) + 1}.${Math.floor((pos % 1) * 4) + 1}<span style="color:${hex2rgba("#FFFFFF", .35)}">/${cl.len}</span>`; }
  if (!rec && !q && !stop) add(d, "div", "mono", `position:absolute;right:8px;top:9px;font-size:10px;font-weight:700;color:${play ? "#EEF0F3" : "#5E6772"}`, right);
  // thumbnail
  const th = add(d, "div", "", `position:absolute;left:11px;top:27px;width:${W - 22}px;height:18px`);
  th.innerHTML = thumb(cl, W - 22, 18, {alpha: rec ? .9 : play ? .95 * dim : .42, ph: play ? cs.play : undefined});
  if (rec) th.querySelectorAll("rect,path").forEach(e => e.setAttribute("fill", "#FF8080"));
  // progress bar (light sweeps the slab, beam at the playhead)
  if (play) {
    const px = 3 + (W - 6) * cs.play;
    add(d, "div", "", `position:absolute;left:${px - 1}px;top:4px;width:2px;height:${H - 8}px;border-radius:1px;background:linear-gradient(rgba(255,255,255,0), rgba(255,255,255,.85) 30%, rgba(255,255,255,.85) 70%, rgba(255,255,255,0))`);
    add(d, "div", "", `position:absolute;left:${px - 12}px;top:2px;width:24px;height:${H - 4}px;background:radial-gradient(12px 28px at 50% 50%, rgba(255,255,255,.14), rgba(255,255,255,0))`);
    add(d, "div", "", `position:absolute;left:11px;right:11px;bottom:5px;height:3px;border-radius:2px;background:rgba(0,0,0,.35)`);
    add(d, "div", "", `position:absolute;left:11px;bottom:5px;width:${(W - 22) * cs.play}px;height:3px;border-radius:2px;background:${col};box-shadow:0 0 6px ${col}`);
    if (cs.lineAt) add(d, "div", "", `position:absolute;left:${11 + (W - 22) * cs.lineAt - 1}px;bottom:2px;width:2px;height:9px;border-radius:1px;background:#FFB020;box-shadow:0 0 6px #FFB020`);
  }
  if (q) { // queued to play: amber outline and tint; its own countdown ring, or NEXT when the scene column counts
    d.style.background = "linear-gradient(180deg, #221C10, #17140D)";
    if (q.ring === false) add(d, "div", "", `position:absolute;right:8px;top:9px;font-size:9px;font-weight:700;letter-spacing:.12em;color:#FFB020`, "NEXT");
    else countRing(d, W - 33, 4, 27, q.n, q.of || 4, q.frac ?? .5);
  }
  if (stop) { // queued to stop: stop square + beats left
    add(d, "div", "", `position:absolute;right:9px;top:8px;height:16px;padding:0 5px;border-radius:5px;background:#FFB020;display:flex;align-items:center;gap:4px;box-shadow:0 0 10px rgba(255,176,32,.5)`,
      `<i style="width:7px;height:7px;border-radius:1px;background:#140C00"></i><span class="mono" style="font-size:10px;font-weight:700;color:#140C00">${stop.n}</span>`);
    d.style.filter = "brightness(.86)";
  }
  if (rec) {
    add(d, "div", "", `position:absolute;right:8px;top:8px;height:16px;padding:0 6px;border-radius:5px;background:#FF2D2D;display:flex;align-items:center;gap:4px;font-size:9px;font-weight:700;letter-spacing:.1em;color:#fff;box-shadow:0 0 10px rgba(255,45,45,.6)`,
      `<i style="width:6px;height:6px;border-radius:3px;background:#fff"></i>REC`);
    add(d, "div", "", `position:absolute;left:11px;right:11px;bottom:5px;height:3px;border-radius:2px;background:rgba(255,45,45,.2)`);
    add(d, "div", "", `position:absolute;left:11px;bottom:5px;width:${(W - 22) * (cs.recFrac ?? .6)}px;height:3px;border-radius:2px;background:#FF2D2D;box-shadow:0 0 6px #FF2D2D`);
  }
  return d;
}

// mini pad grid (8 x 8) for legends; fn(i, j) -> css background/shadow
function pads(parent, x, y, sz, gap, fn) {
  const g = add(parent, "div", "", `position:absolute;left:${x}px;top:${y}px;width:${8 * sz + 7 * gap + 12}px;height:${8 * sz + 7 * gap + 12}px;border-radius:9px;background:#0A0C0F;box-shadow:inset 0 2px 5px rgba(0,0,0,.7)`);
  for (let j = 0; j < 8; ++j) for (let i = 0; i < 8; ++i)
    add(g, "div", "", `position:absolute;left:${6 + i * (sz + gap)}px;top:${6 + j * (sz + gap)}px;width:${sz}px;height:${sz}px;border-radius:${Math.max(2, sz / 6)}px;${fn(i, j)}`);
  return g;
}
function padCss(cl, state) {
  // One RGB per pad: pulses are drawn as a split swatch (the two ends of the pulse).
  if (!cl) return "background:#15181C";
  const c = PAL[cl.c];
  if (state === "rec") return "background:linear-gradient(135deg,#FF2D2D 50%,#3A0C0E 50%);box-shadow:0 0 8px rgba(255,45,45,.6)";
  if (state === "play") return `background:${c};box-shadow:0 0 8px ${hex2rgba(c, .8)}`;
  if (state === "queued") return `background:linear-gradient(135deg,${hex2rgba(c, .28)} 50%,${c} 50%)`;
  if (state === "stopping") return `background:linear-gradient(135deg,${c} 50%,${hex2rgba(c, .28)} 50%)`;
  if (state === "held") return "background:#fff;box-shadow:0 0 10px rgba(255,255,255,.6)";
  return `background:${hex2rgba(c, .28)}`;
}

// 1-bit OLED (128 x 32): drawn at 4x on a canvas, each 4 x 4 block thresholded to one pixel, shown with hard pixels.
// o: {head, tag, inv, val, chip, bar (0..1), pips [0|1], frame}
function oled(parent, x, y, scale, o) {
  const K = 4, cv = document.createElement("canvas"); cv.width = 128 * K; cv.height = 32 * K;
  const g = cv.getContext("2d");
  g.scale(K, K);
  g.fillStyle = "#000"; g.fillRect(0, 0, 128, 32);
  g.textBaseline = "top";
  if (o.inv) { g.fillStyle = "#fff"; g.fillRect(0, 0, 128, 12); }
  g.fillStyle = o.inv ? "#000" : "#fff";
  g.font = "bold 10px Mono"; g.fillText(o.head, 2, 1);
  g.font = "bold 8px Mono"; const tw = g.measureText(o.tag).width; g.fillText(o.tag, 126 - tw, 2);
  g.fillStyle = "#fff"; g.font = "bold 11px Mono"; g.fillText(o.val, 2, 13);
  if (o.chip) { g.font = "bold 7px Mono"; const cw = g.measureText(o.chip).width + 4, cx = 126 - cw; g.strokeStyle = "#fff"; g.lineWidth = 1; g.strokeRect(cx + .5, 13.5, cw, 9); g.fillText(o.chip, cx + 2, 15); }
  if (o.bar !== undefined) { for (let i = 2; i < 126; i += 2) g.fillRect(i, 29, 1, 1); g.fillRect(2, 26, 122 * o.bar, 5); g.fillRect(2 + 122 * o.bar - 1, 25, 2, 7); }
  if (o.pips) o.pips.forEach((p, i) => { const w = 124 / o.pips.length; if (p) g.fillRect(2 + i * w, 25, w - 2, 6); else g.fillRect(2 + i * w, 30, w - 2, 1); });
  if (o.frame) { g.strokeStyle = "#fff"; g.lineWidth = 1; g.strokeRect(.5, .5, 127, 31); }
  const src = g.getImageData(0, 0, 128 * K, 32 * K).data;
  const out = document.createElement("canvas"); out.width = 128; out.height = 32;
  const og = out.getContext("2d"), im = og.createImageData(128, 32);
  for (let py = 0; py < 32; ++py) for (let px = 0; px < 128; ++px) {
    let sum = 0;
    for (let dy = 0; dy < K; ++dy) for (let dx = 0; dx < K; ++dx) sum += src[((py * K + dy) * 128 * K + px * K + dx) * 4];
    const v = sum / (K * K) > (o.inv && py < 12 ? 215 : 70) ? 255 : 0, q = (py * 128 + px) * 4;
    im.data[q] = v * .86; im.data[q + 1] = v * .95; im.data[q + 2] = v; im.data[q + 3] = 255;
  }
  og.putImageData(im, 0, 0);
  const box = add(parent, "div", "", `position:absolute;left:${x}px;top:${y}px;width:${128 * scale + 12}px;height:${32 * scale + 12}px;border-radius:7px;background:#050607;box-shadow:inset 0 0 0 1px rgba(255,255,255,.06)`);
  out.style.cssText = `position:absolute;left:6px;top:6px;width:${128 * scale}px;height:${32 * scale}px;image-rendering:pixelated;filter:drop-shadow(0 0 2px rgba(200,230,255,.25))`;
  box.appendChild(out);
  return box;
}
