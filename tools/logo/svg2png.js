const {chromium}=require('playwright');
(async()=>{const [svg,out,scale,bg]=process.argv.slice(2);
const b=await chromium.launch();const p=await b.newPage({viewport:{width:2172,height:724},deviceScaleFactor:+scale});
await p.goto('http://localhost:8765/'+svg);
if(bg)await p.evaluate(c=>{document.documentElement.style.background=c},bg);
await p.screenshot({path:out,omitBackground:!bg});await b.close();})();
