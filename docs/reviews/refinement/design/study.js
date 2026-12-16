// Static design prototype. Fictional data. No audio or device access.
const canvas=document.querySelector('canvas'), g=canvas.getContext('2d')
const pages=['Perform','Step','Sound','Mixer','Sampler','Browser','XY']
const tracks=['KICK','SNARE','CLAP','HAT CL','HAT OP','PERC','BASS','CHORDS']
const machines=['KICK','SNARE','SNARE','HAT','HAT','PERC','VA MONO','VA POLY']
const hits=[[0,4,8,12],[4,12,15],[4,12],[0,2,3,4,6,8,10,11,12,14],[2,6,10,14],[3,7,9,13],[0,2,4,7,8,10,12,15],[0,6,8,14]]
const values=['91 Hz','58','−22','LP24','5 ms','125 ms','60','180 ms']
const controls=['CUTOFF','RESO','ENV AMT','TYPE','ATTACK','DECAY','SUSTAIN','RELEASE']
const qval=[.28,.58,.34,.72,.16,.41,.6,.51]
const level=[.85,.68,.44,.74,.56,.51,.78,.62]
const query=new URLSearchParams(location.search)
let theme=+query.get('t')||0, page=+query.get('p')||0, track=6, pos=6, mute=[5], xy=[.64,.36], slice=2, step=4, playing=false
let t,c,hot=[],qdrag=-1
function box(x,y,w,h,fill,r=0){
 g.fillStyle=fill
 if(!r)g.fillRect(x,y,w,h)
 else {g.beginPath();g.roundRect(x,y,w,h,r);g.fill()}
}
function txt(s,x,y,size,color=t.text,align='left',font='Bold',max=1300){
 g.font=size+'px '+font+', sans-serif'; g.textAlign=align;g.textBaseline='middle'
 g.fillStyle=color;g.fillText(s,x,y,max)
}
function small(s,x,y,col=t.sub,align='left'){txt(s,x,y,16,col,align,'Mono')}
function dot(x,y,r,col){g.fillStyle=col;g.beginPath();g.arc(x,y,r,0,Math.PI*2);g.fill()}
function line(x,y,a,b,col=t.line,n=1){g.strokeStyle=col;g.lineWidth=n;g.beginPath();g.moveTo(x,y);g.lineTo(a,b);g.stroke()}
function hit(x,y,w,h,fn){hot.push({x,y,w,h,fn})}
function stroke(pts,col,width=3){g.lineJoin='round';g.beginPath();for(const [x,y] of pts)g.lineTo(x,y);g.strokeStyle=col;g.lineWidth=width;g.stroke()}
function fill(x,y,w,h,v,color,base=t.line){box(x,y,w,h,base);box(x,y,w*v,h,color)}
function cap(s,x,y,w,h,col,active=false){
 box(x,y,w,h,active?col:t.panel,theme===0?5:1)
 txt(s,x+w/2,y+h/2,23,active?t.bg:col,'center','Bold',w-10)
}
const nn=n=>String(n).padStart(2,'0')
function header(){
 box(0,0,1280,800,t.bg)
 txt('KERN',22,37,43,t.text)
 line(123,14,123,58)
 txt('LIVE SET 13',143,27,22,t.label);small('KIT 01',143,51)
 const names=['PERFORM','STEP','SOUND','MIXER','CHAIN']
 const selected=page<4?page:page===6?0:2
 for(let i=0;i<5;i++){
  const x=275+i*108
  if(i===selected){box(x,0,106,72,t.panel);box(x,68,106,4,t.text)}
  txt(names[i],x+53,37,23,i===selected?t.text:t.sub,'center')
  if(i<4)hit(x,0,108,72,()=>choose(theme,i))
 }
 small('BAR',840,22);txt('008.'+(1+Math.floor(pos/4)),840,48,29)
 txt('124.0',1008,37,40,t.text,'right');small('BPM',1018,41)
 box(1070,11,66,50,t.play,4);stroke([[1096,25],[1116,36],[1096,47],[1096,25]],t.bg,3);g.fillStyle=t.bg;g.fill()
 hit(1070,0,68,72,toggle)
 small('CPU',1155,22);txt('34%',1155,48,26)
 for(let row=0;row<2;row++)for(let i=0;i<10;i++)box(1210+i*5,22+row*18,4,12,i<7+row?t.play:t.line)
 box(0,71,1280,1,t.line)
}
function strip(){
 const alt=[null,0,null,1,2,2,3][page], names=alt===null?controls:otherStrips[alt][0], data=alt===null?values:otherStrips[alt][1]
 const bank=['FILTER','TRIG','FILTER','LEVELS','SAMPLE','SAMPLE','XY FX'][page]
 box(0,646,1280,154,t.well);box(0,646,1280,1,t.line)
 txt('T'+nn(track+1)+'   /   '+tracks[track],20,667,21,c)
 txt(bank,1260,667,19,t.sub,'right')
 for(let i=0;i<8;i++){
  let x=i*160, a=i===0?t.queue:t.label
  box(x,689,160,111,i===0?t.hi:t.panel)
  box(x,689,1,111,t.bg)
  if(i===0)box(x,688,160,3,a)
  txt(names[i],x+16,711,20,a);small('Q'+(i+1),x+144,711,t.sub,'right')
  txt(data[i],x+16,750,36,i===0?a:t.text)
  if(theme===1){
   for(let j=0;j<20;j++)box(x+16+6.5*j,779,5,7,j<qval[i]*20?a:t.line)
  }else if(theme===2){
   line(x+16,782,x+144,782,t.dim,2)
   for(let j=0;j<9;j++)box(x+16+j*16,778,1,8,t.dim)
   dot(x+16+128*qval[i],782,6,a)
  }else{fill(x+16,780,128,4,qval[i],a);box(x+15+128*qval[i],776,3,12,a)}
 }
}
function lanes(y,h,w,scale){
 const x=theme===1?258:210, cw=(w-x-42)/16, head=x+pos*cw+Math.floor(pos/4)*4
 for(let k=0;k<16;k++){
  const s=x+cw*k+Math.floor(k/4)*4
  if(k%4===0)small(nn(k+1),s,y-22,t.label)
  if(k===pos)box(s,y-31,cw-4,5,t.text)
 }
 for(let i=0;i<8;i++){
  const top=y+i*h, mid=top+h/2, sel=i===track, off=mute.includes(i), col=off?t.dim:t.track[i]
  box(14,top,w-14,h-2,sel?t.hi:t.well,theme?0:4)
  box(14,top,sel?7:3,h-2,col)
  small(nn(i+1),29,mid,col)
  txt(tracks[i],65,mid,sel?26:24,off?t.sub:t.text)
  if(theme===1)txt(machines[i],150,mid,18,t.sub)
  box(x-56,mid-19,40,38,off?t.label:t.panel,3)
  txt('M',x-36,mid,20,off?t.bg:t.sub,'center')
  hit(14,top,x-76,h,()=>{track=i});hit(x-62,top,52,h,()=>{mute=off?mute.filter(n=>n!==i):mute.concat(i)})
  for(let k=0;k<16;k++){
   const s=x+cw*k+Math.floor(k/4)*4, on=hits[i].includes(k), height=h-16
   const base=Math.floor(k/4)%2===0?t.panel:t.hi
   if(theme===2){
    box(s,top+7,cw-4,height,t.line,4);box(s+1,top+7,cw-6,height-3,sel?t.bg:t.panel,4)
    if(on)box(s+1,top+7,cw-6,height-3,col,4)
    dot(s+cw/2-2,mid-1,on?4:2,on?t.bg:t.dim)
   }else{
    box(s,top+7,cw-4,height,sel?t.line:base,theme===1?0:3)
    if(on){
     let a=theme===1?height*(.45+.55*Math.abs(Math.cos(i*8+k))):height
     box(s,top+7+height-a,cw-4,a,col,theme===1?0:3)
     if((k+i)%5===0)box(s+4,top+10,7,5,t.bg)
    }
   }
   if(k===pos){box(s,top+7,cw-4,height,t.text,2);if(on)box(s+6,mid-4,cw-16,8,t.bg)}
  }
  for(let a=0;a<8;a++)box(w-17,top+h-11-a*(h-14)/8,9,(h-14)/8-1,!off&&a<level[i]*8?col:t.line)
 }
}
function perform(){
 if(theme===1){
  box(14,86,1252,93,t.well)
  txt('A1',36,134,54,t.play);txt('INTRO',115,134,51)
  small('NOW',280,133,t.play)
  box(420,85,6,94,t.queue);small('NEXT   /   A2',448,108,t.queue)
  txt('GROOVE',448,146,46,t.queue)
  for(let i=0;i<4;i++)box(724+53*i,106,49,54,i<Math.floor(pos/4)?t.hi:t.queue)
  txt((4-Math.floor(pos/4))+' BEATS',951,133,39,t.queue)
  cap('FILL',1125,102,122,60,t.text)
  small('TRACK',24,202);small('MUTE',198,202)
  lanes(224,51,1266)
 }else{
  const side=914
  small('TRACK',26,106);small('MUTE',151,106)
  lanes(128,58,900)
  box(side,86,352,508,t.well,theme?0:6)
  small('NOW   /   A1',938,115,t.play); small('8 OF 8',1240,115,t.label,'right')
  txt('INTRO',935,168,68)
  for(let j=0;j<8;j++) fill(938+j*38,215,34,6,j<7?1:(pos+1)/16,t.play)
  box(side+12,244,328,106,theme===2?t.queue:t.hi,theme?0:5)
  const next=theme===2?t.bg:t.queue
  small('NEXT   /   A2',942,268,next);txt('GROOVE',942,311,42,next)
  txt(4-Math.floor(pos/4),1228,288,48,next,'right');small('BEATS',1234,327,next,'right')
  small('PATTERNS    /    A',936,378)
  for(let k=0;k<8;k++){
   const x=935+78*k%312,y=399+Math.floor(k/4)*56
   cap('A'+(k+1),x,y,72,50,k===1?t.queue:k<5?t.text:t.dim,k===0)
   if(k===1)box(x,y+47,72,3,t.queue)
  }
  small('SCENE 1',936,540,t.blue);small('SCENE 2',1240,540,t.xy,'right')
  line(937,568,1241,568,t.line,5);box(1007,556,10,24,t.text)
  small('NEXT REC',26,619);txt('REPLACE',132,618,21,t.queue);small('ARP   UP / DOWN',303,619,t.label)
  small('1/16',488,619);small('2 OCT',560,619)
  txt('FILL       1/8       1/16       1/32',1235,618,22,t.label,'right')
 }
}
function title(name,sub,tag){
 txt(name,24,120,40);txt(sub,245,122,24,t.sub);txt(tag,1254,122,24,c,'right')
 line(24,158,1256,158)
}
function axes(x,y,w,h){
 for(let j=0;j<17;j++)line(x+j*w/16,y,x+j*w/16,y+h,j%4?t.panel:t.line)
 for(let j=0;j<7;j++)line(x,y+h*j/6,x+w,y+h*j/6,t.line)
}
function steps(){
 title('STEP   /   A1','BAR 01   /   16 STEPS   /   1⁄16','EDIT  '+nn(step+1))
 const notes=['A1','E2','A1','G1','C2','A1','D2','E2']
 for(let i=0;i<16;i++){
  let x=24+i*77, on=hits[track].includes(i), h=40+Math.abs(Math.cos(i*8))*88
  box(x,185,69,248,step===i?t.hi:t.well,4)
  box(x,185,69,4,i===pos?t.text:step===i?t.queue:i%4?t.line:t.dim)
  small(nn(i+1),x+34,215,step===i?t.queue:t.label,'center')
  if(on){txt(notes[i%8],x+34,264,27,c,'center');box(x+7,419-h,55,h,c,3)}
  else line(x+19,417,x+50,417,t.dim,2)
  hit(x,185,77,248,()=>{step=i})
 }
 small('LOCKS   /   CUTOFF',24,467,t.queue)
 for(let i=0;i<16;i++){
  let x=24+i*77, y=525-40*Math.cos(i*.5)
  box(x,485,69,120,t.well)
  if(hits[track].includes(i)){line(x+34,590,x+34,y,t.queue,2);dot(x+34,y,6,t.queue)}
 }
}
function sound(){
 title('SOUND','ROLLING SUB    /    VA MONO','FILTER   /   LP24')
 box(24,184,772,413,t.well,6);axes(53,263,708,274)
 small('LOW PASS   /   24 dB',54,219);txt('91 Hz',760,224,43,t.queue,'right')
 stroke(Array.from({length:355},(_,i)=>[53+2*i,364-65*Math.exp(-(((i-128)/19)**2))+153/(1+Math.exp(-(i-165)/12))]),t.queue,4)
 line(310,263,310,537,t.queue,1);dot(310,299,8,t.queue)
 ;['20','100','500','2k','10k'].forEach((a,i)=>small(a,54+i*168,566))
 box(813,184,443,413,t.well,6)
 small('AMP ENVELOPE',838,220);axes(841,260,386,189)
 stroke([[841,449],[877,269],[985,354],[1132,354],[1227,449]],c,4)
 for(const [x,y] of [[877,269],[985,354],[1132,354]])dot(x,y,7,c)
 ;['A  5 ms','D  125 ms','S  60','R  180 ms'].forEach((s,i)=>txt(s,838+i*101,504,20,t.label))
 fill(839,556,379,6,.68,c)
}
function mixer(){
 title('MIXER','TRACKS   /   01 – 08','MAIN    −6.0 dB')
 tracks.forEach((s,i)=>{
  let x=20+155*i, col=t.track[i], muted=mute.includes(i)
  box(x,182,151,438,i===track?t.hi:t.well,4);box(x,182,151,5,col)
  txt(s,x+75,220,25,muted?t.sub:col,'center')
  txt(muted?'MUTE':'−'+(1+(1-level[i])*19).toFixed(1),x+75,266,31,t.text,'center')
  for(let n=0;n<29;n++)for(let j=0;j<2;j++)box(x+25+12*j,514-7*n,10,5,!muted&&n<level[i]*29-j?n>23?t.queue:t.play:t.line)
  line(x+94,317,x+94,520,t.line,6)
  for(let j=0;j<11;j++)box(x+121,317+j*20,10,1,t.dim)
  box(x+70,500-170*level[i],47,29,t.text,3);line(x+70,514-170*level[i],x+117,514-170*level[i],t.bg,3)
  cap('M',x+9,550,64,54,t.queue,muted);cap('S',x+78,550,64,54,t.label)
  hit(x,182,151,360,()=>{track=i});hit(x+9,550,64,54,()=>{mute=muted?mute.filter(n=>n!==i):mute.concat(i)})
 })
}

function sampler(){
 title('SAMPLER','BREAK 04     /     SLICE    ·    AUTO','16 SLICES')
 const x0=24,w=77
 for(let i=0;i<16;i++){
  const x=x0+i*w
  box(x,183,w-2,273,i===slice?t.hi:t.well)
  small(nn(i+1),x+10,206,i===slice?t.text:t.sub)
  box(x,180,2,275,i===slice?t.queue:t.line)
  for(let n=0;n<36;n++){
    const a=4+Math.exp(-n/(8+(i%3)*3))*(50+48*Math.cos(n*13+i*5)**2)*(.6+.4*Math.cos(i*4)**2)
    box(x+3+2*n,338-a,1.8,2*a,i===slice?t.queue:t.blue)
  }
  hit(x,185,w,273,()=>{slice=i})
 }
 ;['START','END','SENSITIVITY','CHOP BY'].forEach((a,i)=>{
  let x=24+i*195;small(a,x,522);txt([slice*125+' ms',(slice+1)*125+' ms','68 %','TRANSIENT'][i],x,566,33)
 })
 cap('SLICE KIT',820,509,200,76,t.blue)
 cap('KIT + REMIX',1032,509,224,76,t.blue,true)
}
function browser(){
 title('SAMPLES','EXPANSIONS    /    STUDIO','READ ONLY')
 ;['DRUMS','KEYS','SAMPLES','FAVORITES','RECENT'].forEach((a,i)=>cap(a,24+156*i,168,152,58,t.text,i===1))
 const names=['After Hours','Amber','Beat 12','Daybreak','Dusk','Mineral']
 names.forEach((s,i)=>{
  const y=236+65*i
  box(24,y,776,62,i===slice%6?t.blue:t.well,3)
  const ink=i===slice%6?t.bg:t.label
  small(nn(i+1),42,y+32,ink);txt(s,100,y+31,28,ink);txt('KEYGROUP',575,y+31,20,ink);txt(i===2?'FAV':'+',753,y+30,22,ink)
  hit(24,y,776,62,()=>{slice=i})
 })
 small('PREVIEW',844,197,t.blue);txt(names[slice%6],844,254,45)
 for(let n=0;n<192;n++){
  let h=8+Math.sin(n*.034)**2*(36+27*Math.sin(n*3)**2)
  box(846+2*n,360-h,1.5,h*2,n<80?t.blue:t.dim)
 }
 cap('CHORDS',844,461,190,61,t.text);cap('CANCEL',1044,461,190,61,t.text)
 cap('ASSIGN NEXT BAR',844,539,390,72,t.blue,true)
}
function pad(){
 title('XY FX','FILTER    /    DELAY','MOMENTARY')
 box(24,184,884,432,t.well)
 for(let i=1;i<32;i++)for(let j=1;j<16;j++)dot(24+27.625*i,184+27*j,i%4||j%4?1.5:2,t.dim)
 let x=24+xy[0]*884,y=184+xy[1]*432
 line(24,y,908,y,t.xy,2);line(x,184,x,616,t.xy,2)
 dot(x,y,33,t.xy+'44');dot(x,y,16,t.xy);dot(x,y,6,t.bg)
 hit(24,184,884,432,(a,b)=>{xy=[(a-24)/884,(b-184)/432]})
 ;['X   CUTOFF','Y   FEEDBACK'].forEach((s,i)=>{
  const v=i?1-xy[1]:xy[0]
  small(s,951,222+i*148);txt(i?Math.round(v*100)+' %':(Math.pow(10,2*v)*.1).toFixed(2)+' kHz',951,272+i*148,44,t.xy)
  fill(951,316+i*148,288,6,v,t.xy)
 })
 cap('HOLD',951,533,288,64,t.xy)
}
const otherStrips=[
 [['NOTE','VELOCITY','LENGTH','MICRO','COND','PROB','RETRIG','RATE'],['A1','107','1/16','+2','NONE','100%','OFF','1/16']],
 [['KICK','SNARE','CLAP','HAT CL','HAT OP','PERC','BASS','CHORDS'],level.map(n=>'−'+(1+(1-n)*19).toFixed(1))],
 [['TUNE','FINE','MODE','GRID','WIDTH','LEVEL','START','LENGTH'],['0 st','0 ct','SLICE','AUTO','100%','0 dB','0%','100%']],
 [['X','Y','TIME','FEEDBACK','DEPTH','MIX','REVERB','LEVEL'],['64%','64%','1/4','42%','54%','81%','20%','0 dB']]
]
function render(){
 t=themes[theme]; c=t.track[track];hot=[]
 header();[perform,steps,sound,mixer,sampler,browser,pad][page]()
 strip()
}
function choose(a,b){
 theme=a;page=b
 document.querySelectorAll('[data-t]').forEach(x=>x.ariaPressed=String(+x.dataset.t===a))
 document.querySelectorAll('[data-p]').forEach(x=>x.ariaPressed=String(+x.dataset.p===b))
 document.querySelector('#brief').textContent=themes[theme].note
 document.querySelector('#hint').textContent=['Select a lane or tap M','Select a step','Filter and envelope study','Select a strip or tap M','Choose a waveform slice','Select a sound','Move the XY point'][b]
 render()
}
function toggle(){
 if(playing){clearInterval(playing);playing=false}
 else playing=setInterval(()=>{pos=(pos+1)%16;render()},60000/124/4)
 document.querySelector('#clock').textContent=playing?'Freeze':'Run clock'
}
function pointer(e){
 const r=canvas.getBoundingClientRect(),x=(e.clientX-r.left)*1280/r.width,y=(e.clientY-r.top)*800/r.height
 for(const a of hot)if(x>=a.x&&x<a.x+a.w&&y>=a.y&&y<a.y+a.h){a.fn(x,y);render();return}
}
canvas.onpointerdown=pointer;canvas.onpointermove=e=>{if(e.buttons&&page===6&&e.offsetY>canvas.clientHeight*.23)pointer(e)}
document.onkeydown=e=>{
 if(e.key>='1'&&e.key<='3')choose(+e.key-1,page)
 if(e.key==='ArrowRight'||e.key==='ArrowLeft')choose(theme,(page+(e.key==='ArrowRight'?1:6))%7)
}
document.querySelector('#clock').onclick=toggle
for(const [id,names] of [['t',themes.map(t=>t.name)],['p',pages]]){
 names.forEach((label,i)=>{
  const b=document.createElement('button');b.textContent=label;b.dataset[id]=i
  b.onclick=()=>choose(id==='t'?i:theme,id==='p'?i:page)
  document.getElementById(id).append(b)
 })
}
Promise.all(['Bold','Mono'].map(n=>document.fonts.load('22px '+n))).then(()=>{choose(theme,page);window.ready=true})
