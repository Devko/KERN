// node build.cjs <output.html> [folder containing the native demo renders]
const fs=require('node:fs'),path=require('node:path')
const read=(f,enc='utf8')=>fs.readFileSync(path.resolve(__dirname,f),enc)
const font='../../../../kern/ui/assets/fonts/'
const encode=f=>read(f,'base64')
const themes=require('./palettes.js')
const native=process.argv[3]
let gallery=''
if(native){
 const items=['current',...themes.map(t=>t.id)]
 const times=['3.5','14.6','35.5','43','25','60.5']
 const labels=['Perform','Held step','Step','Sound','Mixer','XY']
 gallery='<section><h2>Native renderer</h2><p>Current geometry on desktop demo frames. Click any frame for full resolution. These studies change theme tokens only.</p>'
 for(const [i,sec] of times.entries()){
  gallery+='<h3>'+labels[i]+'</h3><div class="grid">'
  for(const id of items)gallery+='<figure><figcaption>'+id+'</figcaption><img alt="'+id+' '+labels[i]+'" src="data:image/png;base64,'+encode(path.resolve(native,id+'-'+sec+'.png'))+'"></figure>'
  gallery+='</div>'
 }
 gallery+='</section><dialog onclick="this.close()"><img alt="Enlarged native frame"></dialog><script>for(const im of document.querySelectorAll("figure img"))im.onclick=()=>{const d=document.querySelector("dialog");d.firstElementChild.src=im.src;d.showModal()}</script>'
}
const html=`<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>KERN / Instrument studies</title><style>
@font-face{font-family:Bold;src:url(data:font/ttf;base64,${encode(font+'BarlowCondensedTF-SemiBold.ttf')})}
@font-face{font-family:Mono;src:url(data:font/ttf;base64,${encode(font+'B612Mono-Regular.ttf')})}
*{box-sizing:border-box}body{margin:0 auto;width:min(94vw,1280px);background:#212326;color:#f6f7f8;font:16px system-ui}
header,nav,footer{display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap}
h1,h2,h3{font:32px Bold;margin:20px 0}h3{margin:25px 0 0}h2{font-size:40px}
p,footer{color:#c4cbd0;font-size:15px}button{background:#32363b;color:#eff2f4;border:0;margin:2px;cursor:pointer;font:20px Bold;padding:8px 17px;border-radius:4px}button[aria-pressed=true]{background:#e5e9ec;color:#15171a}
canvas{display:block;width:100%;margin:12px auto;touch-action:none}section{margin:40px auto}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(520px,100%),1fr));gap:16px}figure{margin:0}figcaption{text-transform:uppercase;font:16px Mono;padding:12px 0}
img{display:block;width:100%;cursor:zoom-in}dialog{border:none;background:none;max-width:99vw;padding:0}dialog img{cursor:zoom-out;max-height:96vh;object-fit:contain}dialog::backdrop{background:#000d}details{margin:50px 0;white-space:pre-wrap}
body.shot{width:1280px}body.shot canvas{margin:0}body.shot>:not(canvas){display:none}
</style><body><header><h1>KERN &nbsp; / &nbsp; Instrument studies</h1><div id="t"></div></header>
<nav><div id="p"></div><button id="clock">Run clock</button></nav>
<canvas width="1280" height="800" aria-label="KERN layout proposal"></canvas>
<footer><span id="brief"></span><span id="hint"></span></footer>
<p>Visual prototype with simulated data and no audio. Use 1–3 to change direction and ← → to switch screens. Only the indicated interactions and clock are simulated.</p>
<script>if(location.search.includes('shot'))document.body.className='shot'
${read('palettes.js')}
${read('study.js')}</script>${gallery}
<details><summary>Typeface licenses</summary>${['BarlowCondensedTF','B612Mono'].map(n=>read(font+n+'-OFL.txt').replaceAll('<','&lt;')).join('\n')}</details></body></html>`
fs.writeFileSync(process.argv[2],html)
