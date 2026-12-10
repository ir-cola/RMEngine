// bike3d.html の立体を .glb に書き出す (1 単位 = 5 mm として、メートルに縮める。前は -X・上は +Y)
//   node export_glb.js 出力.glb   (同じフォルダを http://localhost:8765 で配っておく)
const { chromium } = require('playwright'); const fs = require('fs');
(async () => {
  const b = await chromium.launch(); const p = await b.newPage({ viewport: { width: 800, height: 600 } });
  await p.goto('http://localhost:8765/bike3d.html?pass=view'); await p.waitForFunction('window.done===true');
  const b64 = await p.evaluate(async () => {
    const { GLTFExporter } = await import('three/addons/exporters/GLTFExporter.js');
    const sc = window.scene; sc.scale.setScalar(0.005); sc.updateMatrixWorld(true);
    const buf = await new Promise((ok, ng) => new GLTFExporter().parse(sc, ok, ng, { binary: true, onlyVisible: true }));
    let s = ''; const u = new Uint8Array(buf); for (let i = 0; i < u.length; i += 0x8000) s += String.fromCharCode.apply(null, u.subarray(i, i + 0x8000)); return btoa(s);
  });
  fs.writeFileSync(process.argv[2], Buffer.from(b64, 'base64')); console.log(fs.statSync(process.argv[2]).size, 'bytes'); await b.close();
})();
