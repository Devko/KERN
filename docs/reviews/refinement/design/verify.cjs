// Optional desktop smoke test: provide Playwright and a Chromium executable.
const {chromium}=require('playwright'), path=require('node:path'), {pathToFileURL}=require('node:url')
;(async()=>{
 const browser=await chromium.launch({executablePath:process.env.CHROME || undefined, headless:true})
 try{
 const p=await browser.newPage({viewport:{width:1280,height:800}})
 const errors=[]
 p.on('pageerror',e=>errors.push(e.message))
 const url=pathToFileURL(path.resolve(process.argv[2])).href
 await p.goto(url+'?shot')
 await p.waitForFunction(()=>window.ready,null,{timeout:5000})
 for(let i=0;i<3;i++)for(let j=0;j<7;j++){
   const name=await p.evaluate(([i,j])=>{choose(i,j);return themes[i].id+'-'+pages[j]},[i,j])
   await p.screenshot({path:path.join(process.argv[3],name+'.png')})
 }
 await p.goto(url)
 await p.waitForFunction(()=>window.ready)
 await p.getByRole('button',{name:'Signal'}).click()
 await p.getByRole('button',{name:'Step',exact:true}).click()
 if(!await p.evaluate(()=>page===1&&theme===1))throw Error('Switching studies failed')
 console.log('21 frames drawn, native gallery size',await p.locator('figure').count())
 if(errors.length)throw Error(errors.join('\n'))
 }finally{await browser.close()}
})().catch(err=>{console.error(err);process.exitCode=1})
