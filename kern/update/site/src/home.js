<script>
"use strict";
// The old page lived at / with #dev or #stable: send those links on.
if (location.hash === "#dev" || location.hash === "#stable") location.replace("/releases/" + location.hash);
(async () => {
  const el = document.getElementById("latest");
  for (const ch of ["stable", "dev"]) {
    try {
      const r = await fetch("/" + ch + "/manifest.json", { cache: "no-cache" });
      const t = r.ok ? await r.text() : "";
      if (!t || t.trimStart().startsWith("<")) continue;
      const m = JSON.parse(t);
      el.textContent = "Latest " + ch.toUpperCase() + " build: " + m.version + ", " + m.date + ". ";
      const a = document.createElement("a"); a.href = "/releases/#" + ch; a.textContent = "Details"; el.append(a);
      return;
    } catch (e) { /* the line is empty or unreachable: try the next */ }
  }
})();
</script>
