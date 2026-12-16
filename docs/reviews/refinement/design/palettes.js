// Order of the tone ramp is independent of polarity.
const themes = [
 {id:'graphite', name:'Graphite', note:'Low light · pattern and sound in focus',
 ramp:'101316 171B20 1E242B 293039 38414D 606D7A A5B1BF C7D0DC F4F7FA',
 accents:'FFB254 7BE5AE 71D8F4 BBA4FF FF6965', tracks:'FF9266 FAD264 F891B8 64C9EF 64DDCB CA91EF 86E5AB A0A8FF'},
 {id:'signal', name:'Signal', note:'Live set · countdown and transport in focus',
 ramp:'050708 0E1215 151C21 202A2F 3A484F 66777D B7C6CA D2DEDF F9FCFE',
 accents:'FFC347 C6FF47 43E6FF CDA5FF FF6557', tracks:'FF7D4A FFCD48 FC83CA 58DBFF 33F0CE B988FF C6FF47 91ADFF'},
 {id:'ivory', name:'Ivory', note:'Daylight · beat groups and playing dynamics in focus',
 ramp:'F3EDDE ECE5D5 E2DCCB D7CEBC C5BAA5 958A76 625C50 4B463C 26241E',
 accents:'A4450A 006351 005E7B 6E4790 B82E2C', tracks:'B74B24 935E05 AB3960 206389 18726F 814996 15674A 534E90'}
].map(t=>{
 const hex=s=>s.split(' ').map(x=>'#'+x)
 const [bg,well,panel,hi,line,dim,sub,label,text]=hex(t.ramp)
 const [queue,play,blue,xy,red]=hex(t.accents)
 return {...t,bg,well,panel,hi,line,dim,sub,label,text,queue,play,blue,xy,red,track:hex(t.tracks)}
})
if(typeof module!=='undefined')module.exports=themes
