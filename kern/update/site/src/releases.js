<script>
"use strict";
const box = document.getElementById("rel");
const cache = {}, cards = {};
function row(k, v) { const dt = document.createElement("dt"), dd = document.createElement("dd"); dt.textContent = k; if (v instanceof Node) dd.appendChild(v); else dd.textContent = v; return [dt, dd]; }
function link(href, text) { const a = document.createElement("a"); a.href = href; a.textContent = text; return a; }
function mb(n) { return (n / 1048576).toFixed(1) + " MB"; }
async function getJson(url) {
  const r = await fetch(url, { cache: "no-cache" });
  if (r.status === 404) throw new Error("none");
  if (!r.ok) throw new Error("HTTP " + r.status);
  const text = await r.text();
  if (text.trimStart().startsWith("<")) throw new Error("none");   // a page, not JSON
  return JSON.parse(text);
}
async function show(ch) {
  box.textContent = "Loading…";
  try {
    const m = cache[ch] || (cache[ch] = await getJson("/" + ch + "/manifest.json"));
    const dl = document.createElement("dl");
    const rows = [
      row("Version", m.version),
      row("Release", "#" + m.seq + (m.promoted_from ? " (promoted from " + m.promoted_from.toUpperCase() + ")" : "")),
      row("Date", m.date),
      row("Size", mb(m.size)),
      row("Needs", "starter ABI " + m.starter_abi + (m.min_fw ? ", firmware " + m.min_fw + " or newer" : "")),
    ];
    const gh = "https://github.com/Devko/KERN", v = String(m.version || "");
    const chg = document.createElement("span");
    chg.append(link(gh + "/blob/main/CHANGELOG.md#" + v.toLowerCase().replace(/[^a-z0-9]/g, ""), "changelog"));
    if (m.seq >= 2 && /^v[0-9][0-9a-z.+_-]*$/i.test(v)) chg.append(" · ", link(gh + "/releases/tag/" + v, "GitHub release " + v));
    rows.splice(3, 0, row("Changes", chg));
    if (m.notes) rows.splice(3, 0, row("Notes", Object.assign(document.createElement("span"), { className: "notes", textContent: m.notes })));
    const files = document.createElement("span");
    files.append(link("/" + ch + "/manifest.json", "manifest.json"), " · ", link("/" + ch + "/manifest.json.sig", "signature"), " · ", link("/" + ch + "/" + m.archive, m.archive));
    rows.push(row("Update files", files), row("SHA-512", m.sha512));
    for (const [a, b] of rows) dl.append(a, b);
    box.replaceChildren(dl);
  } catch (e) {
    box.replaceChildren(Object.assign(document.createElement("span"), { className: e.message === "none" ? "dim" : "err", textContent: e.message === "none" ? "No release on the " + ch.toUpperCase() + " line yet." : "Could not read the " + ch.toUpperCase() + " line: " + e.message }));
  }
}
async function showFirst(ch) {
  const el = document.getElementById("first");
  el.textContent = "Loading…";
  try {
    const c = cards[ch] || (cards[ch] = await getJson("/" + ch + "/card.json"));
    const f = (n) => "/" + ch + "/" + n;
    const dl = document.createElement("dl");
    const rows = [
      row("Card zip", (() => { const s = document.createElement("span"); s.append(link(f(c.card_zip), c.card_zip), " (" + mb(c.card_size) + ")"); return s; })()),
      row("Starter zip", (() => { const s = document.createElement("span"); s.append(link(f(c.starter_zip), c.starter_zip), " (" + (c.starter_size / 1024).toFixed(0) + " KB)"); return s; })()),
      row("Signed list", (() => { const s = document.createElement("span"); s.append(link(f("card.json"), "card.json"), " · ", link(f("card.json.sig"), "signature")); return s; })()),
      row("Card SHA-512", c.card_sha512),
      row("Starter SHA-512", c.starter_sha512),
    ];
    for (const [a, b] of rows) dl.append(a, b);
    el.replaceChildren(dl);
  } catch (e) {
    el.replaceChildren(Object.assign(document.createElement("span"), { className: "dim", textContent: "No first-install zip on the " + ch.toUpperCase() + " line yet." }));
  }
}
function pick(ch) { show(ch); showFirst(ch); }
for (const i of document.querySelectorAll("input[name=ch]")) i.addEventListener("change", () => { history.replaceState(null, "", "#" + i.value); pick(i.value); });
const start = location.hash === "#dev" ? "dev" : "stable";
document.querySelector("input[value=" + start + "]").checked = true;
pick(start);
</script>
