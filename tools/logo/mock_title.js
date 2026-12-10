// タイトル画面の構図の見本 (エンジンの絵ではない。three.js で置き場所だけ確かめる)
//   node mock_title.js バイク.glb ロボット.glb ロゴ.png 出力.png
const { chromium } = require('playwright'); const fs = require('fs');
(async () => {
  const b = await chromium.launch(); const p = await b.newPage({ viewport: { width: 1920, height: 1080 } });
  const errs = []; p.on('pageerror', e => errs.push(String(e)));
  await p.goto('http://localhost:8765/bike3d.html?pass=view'); await p.waitForTimeout(500);
  const b64 = f => fs.readFileSync(f).toString('base64');
  await p.evaluate(async ([bike, robot, logo]) => {
    const THREE = await import('three'); const { GLTFLoader } = await import('three/addons/loaders/GLTFLoader.js');
    const load = s => new Promise((ok, ng) => new GLTFLoader().parse(Uint8Array.from(atob(s), c => c.charCodeAt(0)).buffer, '', g => ok(g.scene), ng));
    document.body.innerHTML = ''; document.body.style.cssText = 'margin:0;overflow:hidden;background:linear-gradient(#141a3a 0%,#3b3566 38%,#c8705a 58%,#f2b46a 66%)';
    const r = new THREE.WebGLRenderer({ antialias: true, alpha: true, preserveDrawingBuffer: true }); r.setSize(1920, 1080); r.shadowMap.enabled = true; r.shadowMap.type = THREE.PCFSoftShadowMap; document.body.appendChild(r.domElement);
    const sc = new THREE.Scene(); sc.fog = new THREE.Fog(0xd98a62, 30, 160);
    sc.add(new THREE.HemisphereLight(0x8a90c8, 0x5a3a2a, 1.1));
    const sun = new THREE.DirectionalLight(0xffc890, 3.2); sun.position.set(6, 5, 30); sun.castShadow = true; sun.shadow.mapSize.set(4096, 4096);
    Object.assign(sun.shadow.camera, { left: -12, right: 12, top: 12, bottom: -12, near: 1, far: 80 }); sc.add(sun);
    const g = new THREE.Mesh(new THREE.PlaneGeometry(600, 600), new THREE.MeshStandardMaterial({ color: 0x8a5a44, roughness: 1 })); g.rotation.x = -Math.PI / 2; g.receiveShadow = true; sc.add(g);
    for (const [x, z, h, w] of [[-40, 120, 14, 40], [10, 140, 22, 55], [55, 125, 12, 36], [-80, 135, 18, 50], [90, 150, 26, 60]]) { const m = new THREE.Mesh(new THREE.ConeGeometry(w, h, 7), new THREE.MeshStandardMaterial({ color: 0x5a3c48, roughness: 1, flatShading: true })); m.position.set(x, h / 2 - 1, z); sc.add(m); }
    const bk = await load(bike), rb = await load(robot);
    for (const o of [bk, rb]) o.traverse(m => { if (m.isMesh) { m.castShadow = true; m.receiveShadow = true; } });
    bk.position.set(-2.25, 0, 2.6); bk.rotation.y = 0.55; bk.rotation.z = -0.06; sc.add(bk);      // バイク: 右下に止める (少し傾けて、少し内へ向ける)
    rb.position.set(-1.0, 0, 1.3); rb.rotation.y = 0.1; sc.add(rb);                             // 主人公: バイクの左に立ち、奥を向く
    const cam = new THREE.PerspectiveCamera(38, 1920 / 1080, 0.1, 500); cam.position.set(0.6, 1.5, -5.2); cam.lookAt(0.6, 2.05, 20); r.render(sc, cam);
    const ui = document.createElement('div'); ui.style.cssText = 'position:fixed;inset:0;font-family:sans-serif;color:#fff;text-align:center';
    ui.innerHTML = `<img src="data:image/png;base64,${logo}" style="position:absolute;left:50%;top:40px;width:1060px;transform:translateX(-50%);filter:drop-shadow(0 4px 10px #0008)">
      <div style="position:absolute;left:0;right:0;bottom:92px;font-size:38px;letter-spacing:.32em;line-height:1.9;text-shadow:0 2px 8px #000a"><div style="font-weight:700">▶ GAME START</div><div style="opacity:.75">SETTING</div><div style="opacity:.75">EXIT</div></div>
      <div style="position:absolute;left:28px;bottom:20px;font-size:18px;opacity:.6;letter-spacing:.1em">構図の見本 (エンジンの絵ではありません)</div>`;
    document.body.appendChild(ui); await new Promise(ok => setTimeout(ok, 400));
  }, [b64(process.argv[2]), b64(process.argv[3]), b64(process.argv[4])]);
  await p.screenshot({ path: process.argv[5] }); console.log('errors:', errs); await b.close();
})();
