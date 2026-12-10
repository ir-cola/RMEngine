// .glb を読み直して確かめる: 部品の名前・大きさ・位置を出し、表だけを描いて 4 つの向きの絵にする (面が裏返っていれば穴に見える)
//   node check_glb.js 入力.glb 出力.png
const { chromium } = require('playwright'); const fs = require('fs');
(async () => {
  const b = await chromium.launch(); const p = await b.newPage({ viewport: { width: 1600, height: 1000 } });
  const errs = []; p.on('pageerror', e => errs.push(String(e)));
  await p.goto('http://localhost:8765/bike3d.html?pass=view'); await p.waitForTimeout(500);
  const info = await p.evaluate(async b64 => {
    const THREE = await import('three'); const { GLTFLoader } = await import('three/addons/loaders/GLTFLoader.js');
    const bin = Uint8Array.from(atob(b64), c => c.charCodeAt(0)).buffer;
    const gltf = await new Promise((ok, ng) => new GLTFLoader().parse(bin, '', ok, ng));
    document.body.innerHTML = ''; const r = new THREE.WebGLRenderer({ antialias: true, preserveDrawingBuffer: true }); r.setSize(1600, 1000); r.setClearColor(0x20242c); r.setScissorTest(true); document.body.appendChild(r.domElement);
    const sc = new THREE.Scene(); sc.add(gltf.scene); sc.add(new THREE.HemisphereLight(0xffffff, 0x4a5060, 1.5)); const dl = new THREE.DirectionalLight(0xffffff, 2.2); dl.position.set(2, 4, 3); sc.add(dl);
    sc.add(new THREE.GridHelper(4, 8, 0x8090a0, 0x405060)); sc.add(new THREE.AxesHelper(0.6));
    const out = []; gltf.scene.traverse(o => { if (o.isMesh) { const bb = new THREE.Box3().setFromObject(o), wp = o.getWorldPosition(new THREE.Vector3()); out.push(o.name + ' 原点 ' + wp.toArray().map(v => v.toFixed(3)) + ' 箱 ' + bb.min.toArray().map(v => v.toFixed(3)) + ' .. ' + bb.max.toArray().map(v => v.toFixed(3)) + ' 両面=' + [].concat(o.material).map(m => m.side === THREE.DoubleSide)); } });
    const cam = new THREE.PerspectiveCamera(28, 800 / 500, 0.1, 50);
    [[3, 2.2, 3.4], [4.6, 0.5, 0], [0, 0.6, 4.6], [-3, 2.4, -3.4]].forEach((c, i) => { r.setViewport((i % 2) * 800, (1 - (i >> 1)) * 500, 800, 500); r.setScissor((i % 2) * 800, (1 - (i >> 1)) * 500, 800, 500); cam.position.set(...c); cam.lookAt(0, 0.35, 0); r.render(sc, cam); });
    return out;
  }, fs.readFileSync(process.argv[2]).toString('base64'));
  await p.screenshot({ path: process.argv[3] }); console.log(info.join('\n')); console.log('errors:', errs); await b.close();
})();
