// Storyboard frames of the live set flow (docs/concept/11-live-set-flow.md). Each frame is the screen
// (1280 x 800, as the other mocks) and below it the panel: pads, launch column, the LEDs that matter and
// the eight Q-Link OLEDs. Builds on ../common.js (PAL, TRACKS, PATTERNS, add, ring, stepCell, strip).
const FH = 1040;
function tall() { document.documentElement.style.height = FH + "px"; document.body.style.height = FH + "px"; }

const AMBER = "#FFB020", RED = "#FF2D2D", GREEN = "#3BF08A";

// ---------------------------------------------------------------- header (as built, plus the project line)
// o: {mode, pads, pillTone ('red'|'amber'|''), project, dirty, projectNext, tab, quant, count, bar, bpm, playing}
function hdr(o) {
  tall();
  const h = add(document.body, "div", "header");
  add(h, "div", "word", "top:12px", "KERN");
  // Proposed (11 §4 item 5): the project under the wordmark, amber dot = unsaved edits.
  const pc = o.projectNext ? AMBER : "#9AA3AE";
  add(h, "div", "", `position:absolute;left:25px;top:34px;font-size:10px;font-weight:700;letter-spacing:.1em;color:${pc};white-space:nowrap;display:flex;align-items:center;gap:6px`,
      (o.dirty ? `<i style="width:6px;height:6px;border-radius:3px;background:${AMBER};box-shadow:0 0 6px ${AMBER}"></i>` : "") +
      (o.projectNext ? `→ ${o.projectNext}` : o.project));
  const tone = o.pillTone === "red" ? RED : o.pillTone === "amber" ? AMBER : null;
  const pill = add(h, "div", "", `position:absolute;left:150px;top:8px;height:40px;padding:0 16px 0 14px;border-radius:12px;display:flex;flex-direction:column;justify-content:center;` +
      (tone === RED ? `background:linear-gradient(#3A1214,#2A0E10);box-shadow:inset 0 0 0 1px rgba(255,45,45,.5),0 0 18px rgba(255,45,45,.35)` :
       tone ? `background:rgba(255,176,32,.08);box-shadow:inset 0 0 0 1px rgba(255,176,32,.45)` :
       `background:linear-gradient(#1B1F25,#15181D);box-shadow:inset 0 1px 0 rgba(255,255,255,.07)`));
  add(pill, "div", "", `font-size:13px;font-weight:700;letter-spacing:.12em;color:${tone || "#EEF0F3"};display:flex;align-items:center;gap:8px`,
      `<i style="width:7px;height:7px;border-radius:4px;background:${tone || "#EEF0F3"};box-shadow:0 0 6px ${tone || "#fff"}"></i>${o.mode || "STEP SEQ"}`);
  add(pill, "div", "", `font-size:9px;font-weight:700;letter-spacing:.12em;color:${tone ? tone + "bb" : "#7D8691"};margin-left:15px`, o.pads || "STEPS + KEYS");
  const tabs = add(h, "div", "", `position:absolute;left:268px;top:12px;display:flex;gap:4px`);
  for (const n of ["PERFORM", "STEP", "SOUND", "MIXER", "CHAIN"])
    add(tabs, "div", "tab" + (n === (o.tab || "PERFORM") ? " on" : ""), "font-size:11px;padding:0 13px", n);
  const qx = 715;
  const q = add(h, "div", "pill", `left:${qx}px;top:14px;height:28px;color:${AMBER};background:rgba(255,176,32,${o.count ? .16 : .08});box-shadow:inset 0 0 0 1px rgba(255,176,32,${o.count ? .6 : .25})` + (o.count ? ",0 0 16px rgba(255,176,32,.35)" : ""),
      `<span style="color:#7D8691">Q</span>${o.quant || "1 BAR"}`);
  if (o.count) add(q, "div", "mono", `position:absolute;right:-8px;top:-8px;width:18px;height:18px;border-radius:9px;background:${AMBER};color:#1A1205;font-size:11px;font-weight:700;display:flex;align-items:center;justify-content:center;box-shadow:0 0 10px rgba(255,176,32,.7)`, o.count);
  const r = add(h, "div", "hdr-r", "gap:16px");
  add(r, "div", "", "display:flex;flex-direction:column;align-items:center;gap:1px",
      `<div class="lbl" style="font-size:9px">BAR</div><div class="mono" style="font-size:18px;font-weight:700;color:#C9CED5">${o.bar || "001.1"}</div>`);
  add(r, "div", "dots", "", o.playing ? `<i class="on"></i><i></i><i></i><i></i>` : `<i></i><i></i><i></i><i></i>`);
  add(r, "div", "", "display:flex;align-items:baseline;gap:6px",
      `<span class="mono" style="font-size:34px;font-weight:700;letter-spacing:-0.02em;text-shadow:0 0 14px rgba(255,255,255,0.18)">${o.bpm || "124.0"}</span><span class="lbl" style="font-size:10px">BPM</span>`);
  add(r, "div", "play", o.playing ? "" : "background:linear-gradient(#1C2026,#15181D);box-shadow:inset 0 1px 0 rgba(255,255,255,0.08)",
      o.playing ? "<b></b>" : `<i style="width:12px;height:12px;border-radius:2px;background:#C9CED5"></i>`);
  add(r, "div", "", "display:flex;flex-direction:column;gap:5px;width:54px",
      `<div class="lbl" style="font-size:9px;display:flex;justify-content:space-between"><span>CPU</span><span class="mono" style="color:#9AA3AE">${o.playing ? "27%" : "3%"}</span></div>
       <div style="height:3px;border-radius:2px;background:#20252B"><div style="width:${o.playing ? 27 : 3}%;height:3px;border-radius:2px;background:#9AA3AE"></div></div>`);
}

// ---------------------------------------------------------------- PERFORM lanes (as perform.html)
// o: {pos (global sixteenth, -1 = stopped), sel (lane index), dim (0..1 page dim), stopMark}
function lanes(o) {
  const LX = 16, LW = 840, LY = 76, LH = 64, LG = 6, SX = 196, CW = 15, CG = 3, GG = 9;
  const sx = i => SX + i * (CW + CG) + Math.floor(i / 4) * (GG - CG);
  const root = add(document.body, "div", "", `position:absolute;left:0;top:0;width:1280px;height:800px;opacity:${o.dim === undefined ? 1 : o.dim}`);
  for (let i = 0; i < 32; i += 4) add(root, "div", "mono", `position:absolute;left:${LX + sx(i)}px;top:59px;font-size:10px;color:${i % 16 == 0 ? '#7D8691' : '#3A414A'}`, i + 1);
  add(root, "div", "lbl", `position:absolute;left:${LX + 18}px;top:60px;font-size:9px;color:#3A414A`, "TRACK");
  TRACKS.forEach((t, k) => {
    const y = LY + k * (LH + LG), col = PAL[t.c], sel = k === (o.sel ?? 0);
    const lane = add(root, "div", "slab", `left:${LX}px;top:${y}px;width:${LW}px;height:${LH}px;border-radius:12px;`);
    if (sel) lane.style.boxShadow += ", inset 0 0 0 1.5px rgba(255,255,255,.32)";
    if (sel) lane.style.background = `linear-gradient(90deg, ${hex2rgba(col, .13)} 0%, rgba(255,255,255,0) 24%), linear-gradient(180deg, #1A1E24, #13161A)`;
    const playing = o.pos >= 0, pos = playing ? o.pos % t.len : 0;
    const hit = playing && t.steps.includes(pos);
    add(lane, "div", "", `position:absolute;left:0;top:12px;width:4px;height:40px;border-radius:0 3px 3px 0;background:${col};` + (hit ? `box-shadow:0 0 12px ${col}` : "opacity:.75"));
    add(lane, "div", "", `position:absolute;left:18px;top:12px;font-size:18px;font-weight:700;color:${sel ? '#fff' : '#E3E6EA'}`, t.n);
    add(lane, "div", "lbl", `position:absolute;left:18px;top:38px;font-size:10px;color:#69727D`, `${t.len} STEPS`);
    for (const [x, l] of [[122, "M"], [154, "S"]])
      add(lane, "div", "", `position:absolute;left:${x}px;top:18px;width:28px;height:28px;border-radius:8px;display:flex;align-items:center;justify-content:center;font-size:11px;font-weight:700;color:#4C545E;background:rgba(255,255,255,0.035)`, l);
    for (let i = 0; i < 32; ++i)
      stepCell(lane, sx(i), 12, CW, 40, t.steps.includes(i % t.len), col, {ghost: i >= t.len, flash: playing && i === pos && t.steps.includes(pos), beat: i % 4 === 0});
    const px = sx(pos) + CW / 2;
    if (playing) {
      add(lane, "div", "", `position:absolute;left:${px - 13}px;top:4px;width:26px;height:56px;background:radial-gradient(13px 30px at 50% 50%, rgba(255,255,255,.16), rgba(255,255,255,0))`);
      add(lane, "div", "", `position:absolute;left:${px - 1}px;top:6px;width:2px;height:52px;border-radius:1px;background:linear-gradient(rgba(255,255,255,0), rgba(255,255,255,.9) 30%, rgba(255,255,255,.9) 70%, rgba(255,255,255,0))`);
    } else add(lane, "div", "", `position:absolute;left:${sx(0) - 4}px;top:8px;width:2px;height:48px;border-radius:1px;background:rgba(255,255,255,.28)`);
    const m = hit ? t.lvl : playing ? t.lvl * .35 : 0;
    add(lane, "div", "", `position:absolute;left:818px;top:12px;width:5px;height:40px;border-radius:3px;background:#0C0E11`);
    if (m) add(lane, "div", "", `position:absolute;left:818px;top:${12 + 40 * (1 - m)}px;width:5px;height:${40 * m}px;border-radius:3px;background:linear-gradient(${col}, ${hex2rgba(col, .55)})`);
    if (o.stopMark) add(lane, "div", "", `position:absolute;left:790px;top:22px;width:20px;height:20px;border-radius:5px;box-shadow:inset 0 0 0 2px ${AMBER},0 0 10px rgba(255,176,32,.4)`,
      `<i style="position:absolute;left:6px;top:6px;width:8px;height:8px;border-radius:1px;background:${AMBER}"></i>`);
  });
  const bk = add(root, "div", "", `position:absolute;left:${LX}px;top:638px;height:36px;display:flex;gap:10px;align-items:center`);
  const box = add(bk, "div", "", `height:36px;padding:0 10px;border-radius:10px;display:flex;gap:4px;align-items:center;background:#171B20;box-shadow:inset 0 0 0 1px rgba(255,255,255,.14)`);
  add(box, "div", "mono", `font-size:12px;font-weight:700;width:16px;color:#fff`, 1);
  TRACKS.forEach(t => add(box, "div", "", `width:12px;height:18px;border-radius:3px;background:${PAL[t.c]};opacity:.85`));
  return root;
}

// ---------------------------------------------------------------- right column
const RX = 872, RW = 392;
// o: {nowName, nowSlot, nowCol, nowSub, nextLabel, nextName, nextCol, nextSub, ring: {n, left, label, col}, struck}
function nowCard(o) {
  const card = add(document.body, "div", "slab", `left:${RX}px;top:72px;width:${RW}px;height:196px;border-radius:16px;overflow:hidden`);
  card.style.background = `radial-gradient(260px 160px at 18% 30%, ${hex2rgba(o.nowCol, .12)}, rgba(0,0,0,0)), linear-gradient(180deg,#191D23,#121519)`;
  add(card, "div", "lbl", "position:absolute;left:22px;top:20px", `NOW <span style='color:#9AA3AE;margin-left:6px'>${o.nowSlot}</span>` + (o.nowSub ? `<span style='color:#5E6772;margin-left:8px'>${o.nowSub}</span>` : ""));
  add(card, "div", "", `position:absolute;left:20px;top:40px;font-size:${o.nowSize || 50}px;font-weight:700;letter-spacing:-0.02em;color:#fff;text-shadow:0 0 24px ${hex2rgba(o.nowCol, .35)}`, o.nowName);
  add(card, "div", "", `position:absolute;left:22px;top:110px;width:72px;height:4px;border-radius:2px;background:${o.nowCol};box-shadow:0 0 12px ${o.nowCol}`);
  if (o.nextLabel) add(card, "div", "lbl", `position:absolute;left:22px;top:130px;color:${o.nextLabelCol || AMBER}`, o.nextLabel);
  if (o.nextName) {
    const n = add(card, "div", "", `position:absolute;left:20px;top:146px;font-size:${o.nextSize || 30}px;font-weight:700;color:${o.nextCol};white-space:nowrap;` +
      (o.struck ? `opacity:.45;text-decoration:line-through;text-decoration-thickness:3px;text-decoration-color:#9AA3AE` : `text-shadow:0 0 18px ${hex2rgba(o.nextCol, .55)}`), "→ " + o.nextName);
    if (o.nextSub) add(card, "div", "lbl", `position:absolute;left:22px;top:${150 + (o.nextSize || 30)}px;font-size:9px;color:#9AA3AE`, o.nextSub);
  }
  if (o.ring) countRing(card, o.ring);
  return card;
}
function countRing(parent, r) {
  const S = 112, cx = S / 2, rad = 44, n = r.n, left = r.left, col = r.col || AMBER;
  let svg = `<svg width="${S}" height="${S}">`;
  for (let i = 0; i < n; ++i) {
    const a0 = -90 + i * 360 / n + 4, a1 = -90 + (i + 1) * 360 / n - 4;
    const p = a => [cx + rad * Math.cos(a * Math.PI / 180), cx + rad * Math.sin(a * Math.PI / 180)];
    const [x0, y0] = p(a0), [x1, y1] = p(a1);
    const lit = i >= n - left;
    svg += `<path d="M${x0},${y0} A${rad},${rad} 0 0 1 ${x1},${y1}" stroke="${lit ? col : '#262B33'}" stroke-width="7" stroke-linecap="round" fill="none" ${lit ? `style="filter:drop-shadow(0 0 5px ${hex2rgba(col, .8)})"` : ''}/>`;
  }
  svg += `</svg>`;
  add(parent, "div", "", `position:absolute;right:16px;top:32px;width:${S}px;height:${S}px`, svg);
  add(parent, "div", "mono", `position:absolute;right:16px;top:64px;width:${S}px;text-align:center;font-size:${r.big || 36}px;font-weight:700;color:${col};text-shadow:0 0 16px ${hex2rgba(col, .6)}`, r.label);
  add(parent, "div", "lbl", `position:absolute;right:16px;top:106px;width:${S}px;text-align:center;font-size:9px;color:${hex2rgba(col, .75)}`, r.unit || "BEATS");
}
// o: {now: index, next: index, armed: index (red), struck: index, hand: index}
function patternGrid(o) {
  add(document.body, "div", "lbl", `position:absolute;left:${RX + 4}px;top:284px`, "PATTERNS");
  const TW = (RW - 3 * 8) / 4;
  PATTERNS.slice(0, 8).forEach((p, i) => {
    const x = RX + (i % 4) * (TW + 8), y = 302 + Math.floor(i / 4) * 56, label = "A" + (i + 1);
    const t = add(document.body, "div", "", `position:absolute;left:${x}px;top:${y}px;width:${TW}px;height:48px;border-radius:10px;overflow:hidden;`);
    if (!p) { t.style.cssText += "box-shadow:inset 0 0 0 1px rgba(255,255,255,.06)"; add(t, "div", "mono", "position:absolute;left:12px;top:16px;font-size:12px;color:#3A414A", label); return; }
    const c = PAL[p.c], isNow = i === o.now, isNext = i === o.next, armed = i === o.armed, struck = i === o.struck;
    t.style.background = armed ? `linear-gradient(180deg, #5A1416, #3A0E10)` : isNow ? `linear-gradient(180deg, ${hex2rgba(c, .95)}, ${hex2rgba(c, .72)})` : `linear-gradient(180deg, #181C21, #131619)`;
    t.style.boxShadow = armed ? `inset 0 0 0 2px ${RED}, 0 0 22px rgba(255,45,45,.6)` : isNow ? `0 0 20px ${hex2rgba(c, .45)}, inset 0 1px 0 rgba(255,255,255,.5)` :
      isNext ? `inset 0 0 0 2px ${AMBER}, 0 0 16px rgba(255,176,32,.35)` : struck ? `inset 0 0 0 1.5px rgba(255,255,255,.75)` : `inset 0 1px 0 rgba(255,255,255,.06), 0 6px 14px rgba(0,0,0,.4)`;
    if (!isNow && !armed) add(t, "div", "", `position:absolute;left:0;top:10px;width:3px;height:28px;border-radius:0 2px 2px 0;background:${c};box-shadow:0 0 8px ${c}`);
    add(t, "div", "mono", `position:absolute;left:12px;top:7px;font-size:10px;font-weight:700;color:${armed ? '#FF8A8A' : isNow ? 'rgba(0,0,0,.5)' : '#5E6772'}`, label);
    add(t, "div", "", `position:absolute;left:12px;top:21px;font-size:15px;font-weight:700;color:${armed ? '#fff' : isNow ? '#04161A' : '#E3E6EA'}`, p.n);
    if (isNext) add(t, "div", "mono", `position:absolute;right:9px;top:7px;font-size:10px;font-weight:700;color:${AMBER}`, "NEXT");
    if (armed) add(t, "div", "mono", `position:absolute;right:8px;top:7px;font-size:9px;font-weight:700;color:#FF8A8A`, "PLAYING");
  });
}
function scenes(o = {}) {
  const sc = add(document.body, "div", "slab", `left:${RX}px;top:424px;width:${RW}px;height:176px;border-radius:16px`);
  add(sc, "div", "lbl", "position:absolute;left:20px;top:16px", "SCENES");
  add(sc, "div", "lbl", "position:absolute;right:20px;top:16px;color:#C9CED5", `MORPH <span class='mono' style='color:#fff;font-size:12px'>${o.morph || "0%"}</span>`);
  const tile = (x, n, c, a, sub) => {
    const d = add(sc, "div", "", `position:absolute;left:${x}px;top:42px;width:96px;height:116px;border-radius:12px;background:linear-gradient(180deg, ${hex2rgba(c, .30 * a + .05)}, ${hex2rgba(c, .12 * a + .03)});box-shadow:inset 0 1px 0 rgba(255,255,255,.12), inset 0 0 0 1px ${hex2rgba(c, .35)}`);
    add(d, "div", "", `position:absolute;left:0;right:0;top:24px;text-align:center;font-size:44px;font-weight:700;color:${c}`, n);
    add(d, "div", "lbl", `position:absolute;left:0;right:0;bottom:14px;text-align:center;font-size:9px;color:${hex2rgba(c, .8)}`, sub);
  };
  tile(16, "A", "#7FB2FF", .65, "3 PARAMS");
  tile(RW - 112, "B", "#FFA94D", .3, "5 PARAMS");
  const fx0 = 128, fw = RW - 256;
  add(sc, "div", "", `position:absolute;left:${fx0}px;top:98px;width:${fw}px;height:6px;border-radius:3px;background:linear-gradient(90deg,#7FB2FF,#FFA94D);opacity:.55`);
  add(sc, "div", "", `position:absolute;left:${fx0 - 14}px;top:80px;width:28px;height:42px;border-radius:7px;background:linear-gradient(#F4F6F8,#C9CED5);box-shadow:0 6px 14px rgba(0,0,0,.7)`);
}
function perfButtons() {
  ["FILL", "1/8", "1/16", "1/32", "REC"].forEach((n, i) => {
    const w = (RW - 4 * 8) / 5, x = RX + i * (w + 8), rec = n === "REC";
    add(document.body, "div", "", `position:absolute;left:${x}px;top:616px;width:${w}px;height:56px;border-radius:12px;display:flex;align-items:center;justify-content:center;font-size:13px;font-weight:700;letter-spacing:.08em;` +
      (rec ? `color:#FF5A5A;background:linear-gradient(#1E1416,#171113);box-shadow:inset 0 0 0 1px rgba(255,45,45,.25)` : `color:#AEB5BE;background:linear-gradient(#181C21,#131619);box-shadow:inset 0 1px 0 rgba(255,255,255,.06)`), n);
  });
}

// ---------------------------------------------------------------- Q-Link strip with the next-action prompt
const KICK_CELLS = [
  {n: "TUNE", v: .42, val: "49Hz"}, {n: "DECAY", v: .63, val: "65%"}, {n: "PUNCH", v: .76, val: "76%"}, {n: "SWEEP", v: .35, val: "35%"},
  {n: "CLICK", v: .58, val: "58%"}, {n: "DRIVE", v: .22, val: "22%"}, {n: "TONE", v: .48, val: "41%"}, {n: "LEVEL", v: .82, val: "85%"}];
// prompt: {pill, tone ('hand'|'red'|'amber'|track colour hex), text, ctx}
function stripPrompt(title, col, cells, prompt, opt = {}) {
  const s = strip(title, col, ["SOUND", "FILTER / AMP", "FX / SENDS", "TRIG"], opt.bank || 0, cells, opt);
  if (!prompt) return s;
  const b = s.querySelector(".band");
  const bt = b.querySelector(".bank-tabs");
  b.innerHTML = "";
  const tc = prompt.tone === "red" ? RED : prompt.tone === "amber" ? AMBER : prompt.tone === "hand" || !prompt.tone ? "#FFFFFF" : prompt.tone;
  const dark = tc === "#FFFFFF" || tc === AMBER;
  add(b, "div", "", `height:18px;padding:0 10px;border-radius:9px;display:flex;align-items:center;font-size:11px;font-weight:700;letter-spacing:.1em;background:${tc};color:${dark ? "#0A0C0F" : "#fff"};box-shadow:0 0 12px ${hex2rgba(tc.length === 7 ? tc : "#FFFFFF", .45)};white-space:nowrap` + (prompt.struck ? ";text-decoration:line-through" : ""), prompt.pill);
  add(b, "div", "", `font-size:14px;font-weight:600;color:#EEF0F3;white-space:nowrap`, prompt.text);
  if (prompt.ctx) add(b, "div", "lbl", "font-size:10px;color:#5E6772;white-space:nowrap", prompt.ctx);
  b.appendChild(bt);
  return s;
}

// ---------------------------------------------------------------- toast and float cards
function toast(text, mark, y = 64) {
  const t = add(document.body, "div", "float", `left:${640 - 230}px;top:${y}px;width:460px;height:44px;border-radius:12px;display:flex;align-items:center;gap:12px;padding:0 18px;z-index:5`);
  add(t, "div", "", `width:4px;height:22px;border-radius:2px;background:${mark};box-shadow:0 0 8px ${mark}`);
  add(t, "div", "", "font-size:13px;font-weight:700;letter-spacing:.08em;color:#EEF0F3;white-space:nowrap", text);
  return t;
}
function veil(y0 = 56, h = 632, a = .55) { add(document.body, "div", "", `position:absolute;left:0;top:${y0}px;width:1280px;height:${h}px;background:rgba(6,7,8,${a});z-index:3`); }

// ---------------------------------------------------------------- the panel below the screen
// o: {n, title, hands, pads: i -> {c, l, ring}, launch: [{c, l}], leds: [[name, state, col]], oleds: [...], note}
// LED states: off, dim, on, blink (slow), fast. Pad ring: a pulsing or flashing pad (the screen cannot animate).
function panel(o) {
  const P = add(document.body, "div", "", `position:absolute;left:0;top:800px;width:1280px;height:240px;background:linear-gradient(#0B0D10,#060708);box-shadow:inset 0 1px 0 rgba(255,255,255,.08), inset 0 12px 24px rgba(0,0,0,.6)`);
  add(P, "div", "mono", `position:absolute;left:24px;top:12px;font-size:22px;font-weight:700;color:#5E6772`, o.n);
  add(P, "div", "", `position:absolute;left:52px;top:13px;font-size:17px;font-weight:700;color:#EEF0F3;white-space:nowrap`, o.title);
  add(P, "div", "", `position:absolute;left:52px;top:37px;font-size:12px;font-weight:600;color:#9AA3AE;white-space:nowrap`, o.hands);
  if (o.gap) add(P, "div", "lbl", `position:absolute;right:24px;top:16px;color:#5E6772`, o.gap);
  // pads
  const px = 24, py = 62, cs = 19, g = 3;
  for (let i = 0; i < 64; ++i) {
    const s = o.pads(i) || {c: "#222830", l: 0};
    const x = px + (i % 8) * (cs + g), y = py + Math.floor(i / 8) * (cs + g);
    const l = s.l || 0;
    const bg = l <= 0 ? "#101318" : hex2rgba(s.c, .12 + .88 * l);
    const ring = s.ring ? `,0 0 0 2px ${s.ring},0 0 10px ${s.ring}` : "";
    add(P, "div", "", `position:absolute;left:${x}px;top:${y}px;width:${cs}px;height:${cs}px;border-radius:4px;background:${bg};box-shadow:inset 0 1px 0 rgba(255,255,255,${l > .5 ? .35 : .05})${l > .6 ? `,0 0 8px ${hex2rgba(s.c, .6)}` : ""}${ring}`);
  }
  add(P, "div", "lbl", `position:absolute;left:${px}px;top:${py + 176}px;font-size:8px;color:#3A414A`, "PADS");
  // launch column
  const lx = px + 8 * (cs + g) + 6;
  for (let i = 0; i < 8; ++i) {
    const s = (o.launch && o.launch[i]) || {c: "#9AA3AE", l: .15};
    add(P, "div", "", `position:absolute;left:${lx}px;top:${py + i * (cs + g)}px;width:${cs}px;height:${cs}px;border-radius:10px;background:${hex2rgba(s.c, .1 + .9 * s.l)};box-shadow:inset 0 0 0 1px rgba(255,255,255,.06)${s.ring ? `,0 0 0 2px ${s.ring}` : ""}`);
  }
  add(P, "div", "lbl", `position:absolute;left:${lx - 4}px;top:${py + 176}px;font-size:8px;color:#3A414A`, "LAUNCH");
  // LED keys
  const kx = 248, ky = 62;
  (o.leds || []).forEach(([name, st, col], i) => {
    const x = kx + (i % 3) * 104, y = ky + Math.floor(i / 3) * 34;
    const c = col || "#EEF0F3";
    const k = add(P, "div", "", `position:absolute;left:${x}px;top:${y}px;width:96px;height:28px;border-radius:7px;background:linear-gradient(#1A1E24,#14171B);box-shadow:inset 0 1px 0 rgba(255,255,255,.06)`);
    const lv = {off: 0, dim: .3, on: 1, blink: 1, fast: 1}[st];
    const bar = st === "blink" || st === "fast" ? `repeating-linear-gradient(90deg, ${c} 0 ${st === "fast" ? 4 : 9}px, ${hex2rgba(c, .25)} ${st === "fast" ? 4 : 9}px ${st === "fast" ? 8 : 18}px)` : lv ? hex2rgba(c, lv) : "#22272E";
    add(k, "div", "", `position:absolute;left:10px;right:10px;top:4px;height:3px;border-radius:2px;background:${bar};${lv >= 1 ? `box-shadow:0 0 6px ${c}` : ""}`);
    add(k, "div", "", `position:absolute;left:0;right:0;top:10px;text-align:center;font-size:10px;font-weight:700;letter-spacing:.08em;color:${lv >= 1 ? "#EEF0F3" : "#7D8691"}`, name);
  });
  add(P, "div", "lbl", `position:absolute;left:${kx}px;top:${py + 176}px;font-size:8px;color:#3A414A`, "BUTTON LEDS · STRIPED = BLINKING");
  // OLEDs (128 x 32 at 1.22x)
  const ox = 572, oy = 62, ow = 156, oh = 39;
  (o.oleds || []).forEach((d, i) => {
    const x = ox + (i % 4) * (ow + 14), y = oy + Math.floor(i / 4) * (oh + 30);
    const box = add(P, "div", "", `position:absolute;left:${x}px;top:${y}px;width:${ow}px;height:${oh}px;background:#000;border-radius:2px;box-shadow:0 0 0 3px #1A1E24${d.frame ? ",inset 0 0 0 1px #fff" : ""};overflow:hidden;font-family:Mono;color:#fff`);
    if (d.lines) { d.lines.forEach((l, j) => add(box, "div", "", `position:absolute;left:4px;right:4px;top:${2 + j * 12}px;height:12px;font-size:9.5px;font-weight:700;line-height:12px;${l.inv ? "background:#fff;color:#000;padding:0 3px" : ""}`, l.t || l)); }
    else {
      add(box, "div", "", `position:absolute;left:0;right:0;top:0;height:14px;${d.inv ? "background:#fff" : ""}`);
      add(box, "div", "", `position:absolute;left:3px;top:1px;font-size:11px;font-weight:700;color:${d.inv ? "#000" : "#fff"}`, d.n);
      add(box, "div", "", `position:absolute;right:3px;top:3px;font-size:7.5px;font-weight:700;color:${d.inv ? "#000" : "#fff"}`, d.tag || "");
      add(box, "div", "", `position:absolute;left:3px;top:15px;font-size:11px;font-weight:700`, d.v);
      if (d.chip) add(box, "div", "", `position:absolute;right:3px;top:16px;font-size:7.5px;font-weight:700;padding:0 2px;${d.chipInv ? "background:#fff;color:#000" : "box-shadow:inset 0 0 0 1px #fff"}`, d.chip);
      add(box, "div", "", `position:absolute;left:3px;right:3px;top:33px;height:0;border-top:1px dotted #777`);
      add(box, "div", "", `position:absolute;left:3px;top:31px;width:${(ow - 6) * (d.bar || 0)}px;height:5px;background:#fff`);
      if (d.caret !== undefined) add(box, "div", "", `position:absolute;left:${3 + (ow - 6) * d.caret - 2}px;top:28px;width:0;height:0;border-left:3px solid transparent;border-right:3px solid transparent;border-top:3px solid #fff`);
    }
    add(P, "div", "mono", `position:absolute;left:${x}px;top:${y + oh + 4}px;font-size:9px;color:#3A414A`, "Q" + (i + 1));
  });
  if (o.note) add(P, "div", "", `position:absolute;left:${ox}px;top:206px;width:684px;font-size:11px;font-weight:600;color:#7D8691;line-height:14px`, o.note);
}

// Pads of common modes.
function stepSeqPads(track, bright = 1) {
  const t = TRACKS[track], c = PAL[t.c];
  return i => {
    if (i < 32) return t.steps.includes(i % t.len) && i < t.len ? {c, l: .8 * bright} : i < t.len ? {c: "#5E6772", l: .12} : {c: "#222", l: 0};
    const k = i - 32;
    return {c, l: (k % 8 === 0) ? .22 : .05};
  };
}
function clipPads(now, opt = {}) {
  return i => {
    const col = i % 8, row = Math.floor(i / 8);
    if (col > 1) return null;
    const pat = col * 8 + row, p = PATTERNS[pat];
    if (!p) return {c: "#3A414A", l: .06};
    const s = {c: PAL[p.c], l: pat === now ? 1 : .3};
    if (pat === opt.next) { s.l = .7; s.ring = AMBER; }
    if (pat === opt.armed) { s.c = RED; s.l = 1; s.ring = RED; }
    if (pat === opt.hand) s.ring = "#FFFFFF";
    return s;
  };
}
const LAUNCH_STEP = [{c: "#EEF0F3", l: .5}, {c: "#EEF0F3", l: .1}, {c: "#2BD46B", l: .3}, {c: "#7FB2FF", l: .4}, {c: "#FFA94D", l: .25}, {c: "#EEF0F3", l: .2}, {c: "#EEF0F3", l: .2}, {c: "#EEF0F3", l: .2}];
const KICK_OLEDS = [
  {n: "TUNE", tag: "SOUND", v: "49Hz", bar: .42}, {n: "DECAY", tag: "SOUND", v: "65%", bar: .65}, {n: "PUNCH", tag: "SOUND", v: "76%", bar: .76}, {n: "SWEEP", tag: "SOUND", v: "35%", bar: .35},
  {n: "CLICK", tag: "SOUND", v: "58%", bar: .58}, {n: "DRIVE", tag: "SOUND", v: "22%", bar: .22}, {n: "TONE", tag: "SOUND", v: "41%", bar: .41}, {n: "LEVEL", tag: "SOUND", v: "85%", bar: .85}];

// The demo's patterns (ui/data/demo.cpp), so the frames read like the built screens.
PATTERNS.splice(0, 6, {n: "INTRO", c: 7}, {n: "GROOVE", c: 6}, {n: "BREAK", c: 10}, {n: "BUILD", c: 1}, {n: "DROP", c: 12}, {n: "OUTRO", c: 15});
