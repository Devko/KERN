"""Build an offline A/B viewer from the real KERN demo renderer.

Usage: python3 ui/tools/panel-proof.py /path/to/kern-ui /path/to/comparison.html
"""
import base64
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PAGES = [
    ("Perform", "3.5"), ("Step lock", "14.6"), ("Mixer", "25"),
    ("Chain", "32.5", "--page", "chain"), ("Step", "35.5"),
    ("Record", "39"), ("Sound", "43"), ("Scenes", "52"), ("XY", "60.5")
]


def collect(binary):
    env = dict(os.environ, KERN_UI_ASSETS=str(ROOT / "assets"))
    env.setdefault("SDL_VIDEODRIVER", "offscreen")
    result = []
    with tempfile.TemporaryDirectory() as work:
        image = Path(work) / "screen.png"
        for name, time, *extra in PAGES:
            row = [name]
            for theme in ("graphite", "default"):
                subprocess.run([binary, "--demo", "--theme", ROOT / "theme" / (theme + ".theme"),
                                "--at", time, *extra, "--screenshot", image], env=env, check=True)
                row.append("data:image/png;base64," + base64.b64encode(image.read_bytes()).decode())
                image.unlink()
            result.append(row)
    return result


VIEWER = """<!doctype html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>KERN / Graphite and Panel</title>
<style>
body{background:#17191a;color:#c9ceca;font:15px system-ui;max-width:1280px;margin:2vh auto;padding:0 12px}
header,nav,footer{display:flex;flex-wrap:wrap;gap:4px;align-items:center}
header{margin-bottom:12px;justify-content:space-between}
strong{font:700 20px monospace;letter-spacing:2px;color:#f2f1e9}
button{color:inherit;background:transparent;font:inherit;cursor:pointer;padding:7px 10px;border:1px solid #474d4d}
button[aria-pressed=true]{color:#101214;background:#f2f1e9}
img{width:100%;display:block;cursor:pointer;margin:8px 0}
footer{justify-content:space-between;font-size:13px;margin-top:12px}
</style>
<header><strong>KERN</strong><nav id="themes" aria-label="Theme"></nav></header>
<img width="1280" style="aspect-ratio:8/5" id="screen" alt="">
<nav id="pages" aria-label="Screen"></nav>
<footer><span>Click the image to switch themes. Use the arrow keys to change screens.</span>
<span>Desktop renderer · 1280 × 800 · stills</span></footer>
<script>
const frames=FRAMES, names=['Graphite','Panel'], image=document.querySelector('#screen')
let page=0,theme=0
function controls(selector,labels,choose){
  const bar=document.querySelector(selector)
  return labels.map((label,i)=>{
    const button=document.createElement('button')
    button.textContent=label
    button.onclick=()=>{choose(i);show()}
    bar.append(button)
    return button
  })
}
const modes=controls('#themes',names,i=>theme=i), pages=controls('#pages',frames.map(f=>f[0]),i=>page=i)
function show(){
  modes.forEach((b,i)=>b.setAttribute('aria-pressed',i===theme))
  pages.forEach((b,i)=>b.setAttribute('aria-pressed',i===page))
  image.alt=names[theme]+' / '+frames[page][0]
  image.src=frames[page][1+theme]
}
image.onclick=()=>{theme=1-theme;show()}
document.onkeydown=e=>{
  if(e.key==='ArrowRight'||e.key==='ArrowLeft'){
    page=(page+frames.length+(e.key==='ArrowRight'?1:-1))%frames.length
    show()
  }
}
show()
</script></html>"""

if __name__ == "__main__":
    binary, output = sys.argv[1:]
    Path(output).write_text(VIEWER.replace("FRAMES", json.dumps(collect(binary))), encoding="utf-8")
