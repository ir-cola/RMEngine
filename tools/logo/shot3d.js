const {chromium}=require('playwright');
(async()=>{const b=await chromium.launch({args:['--use-gl=swiftshader','--enable-unsafe-swiftshader','--ignore-gpu-blocklist']});
const p=await b.newPage({viewport:{width:1600,height:1200}});
p.on('console',m=>{if(m.type()==='error')console.log('ERR',m.text())});p.on('pageerror',e=>console.log('PAGEERR',e.message));
const [az,el,out]=process.argv.slice(2);
for(const pass of ['normal','id','group']){await p.goto(`http://localhost:8765/bike3d.html?pass=${pass}&az=${az}&el=${el}`);await p.waitForFunction('window.done===true',{timeout:60000});
await p.screenshot({path:`${out}_${pass}.png`,omitBackground:true});}
await b.close();})();
