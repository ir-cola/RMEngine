// bike3d.html の立体をゲーム用の .glb に書き出す
//   node export_glb.js 出力.glb   (同じフォルダを http://localhost:8765 で配っておく)
// - 単位はメートル (1 単位 = 5 mm)。glTF の決まりどおり: Y が上・前は +Z・右手系
// - 原点は 2 つの車輪のまん中の地面
// - 部品は 3 つ: Body / FrontWheel / RearWheel (車輪の原点は軸の中心。X 軸で回せば転がる)
// - 面は表だけを描く形にそろえる: 閉じた形は外向きに、1 枚だけの面は表と裏の 2 枚にする
const { chromium } = require('playwright'); const fs = require('fs');
(async () => {
  const b = await chromium.launch(); const p = await b.newPage({ viewport: { width: 800, height: 600 } });
  await p.goto('http://localhost:8765/bike3d.html?pass=view'); await p.waitForFunction('window.scene!==undefined'); await p.waitForTimeout(500);
  const res = await p.evaluate(async () => {
    const THREE = await import('three');
    const { GLTFExporter } = await import('three/addons/exporters/GLTFExporter.js');
    const sc = window.scene; sc.updateMatrixWorld(true);
    const ORIGIN = [39, -50, 0], PIVOT = { 0: [-150, 0, 0], 1: ORIGIN, 2: [228, 0, 0] }, NAME = { 0: 'FrontWheel', 1: 'Body', 2: 'RearWheel' };
    const bucket = {};   // 組 → [白の {P, N}, 黒の {P, N}]
    sc.traverse(o => {
      if (!o.isMesh) return;
      const g = o.geometry.clone(); g.applyMatrix4(o.matrixWorld);
      const type = o.geometry.type, pos = g.attributes.position, nor = g.attributes.normal, cnt = g.index ? g.index.count : pos.count;
      const at = i => g.index ? g.index.getX(i) : i;
      const closed = type === 'ExtrudeGeometry' || type === 'CylinderGeometry' || (type === 'BufferGeometry' && !!g.index);   // 押し出し・円柱・丸い殻は閉じた形
      let vol = 0;                                                                                                        // 符号つきの体積: 負なら面が内向き
      for (let i = 0; i < cnt; i += 3) { const a = new THREE.Vector3().fromBufferAttribute(pos, at(i)), b2 = new THREE.Vector3().fromBufferAttribute(pos, at(i + 1)), c = new THREE.Vector3().fromBufferAttribute(pos, at(i + 2)); vol += a.dot(b2.cross(c)); }
      const flip = closed && vol < 0;
      const mats = Array.isArray(o.material) ? o.material : [o.material];
      const groups = Array.isArray(o.material) && g.groups.length ? g.groups : [{ start: 0, count: cnt, materialIndex: 0 }];
      const pv = PIVOT[o.userData.grp];
      for (const gr of groups) {
        const m = mats[gr.materialIndex], dst = ((bucket[o.userData.grp] ??= [{ P: [], N: [] }, { P: [], N: [] }]))[m.color.getHex() === 0x14171d ? 1 : 0];
        for (let i = gr.start; i < gr.start + gr.count; i += 3) {
          let k = [at(i), at(i + 1), at(i + 2)]; if (flip) k = [k[0], k[2], k[1]];
          const v = k.map(j => new THREE.Vector3().fromBufferAttribute(pos, j));
          const fn = new THREE.Vector3().subVectors(v[1], v[0]).cross(new THREE.Vector3().subVectors(v[2], v[0])); if (fn.lengthSq() < 1e-12) continue; fn.normalize();
          const vn = k.map(j => m.flatShading || !closed ? fn : new THREE.Vector3().fromBufferAttribute(nor, j).multiplyScalar(flip ? -1 : 1));
          for (let t = 0; t < 3; t++) { dst.P.push(v[t].x - pv[0], v[t].y - pv[1], v[t].z - pv[2]); dst.N.push(vn[t].x, vn[t].y, vn[t].z); }
          if (!closed) for (const t of [0, 2, 1]) { dst.P.push(v[t].x - pv[0], v[t].y - pv[1], v[t].z - pv[2]); dst.N.push(-fn.x, -fn.y, -fn.z); }   // 1 枚だけの面: 裏も作る
        }
      }
    });
    const MAT = [new THREE.MeshStandardMaterial({ name: 'Armor', color: 0xe9edf5, roughness: 0.55, metalness: 0.1 }), new THREE.MeshStandardMaterial({ name: 'Dark', color: 0x14171d, roughness: 0.55, metalness: 0.1 })];
    const root = new THREE.Group(); root.name = 'Bike'; root.scale.setScalar(0.005); root.rotation.y = Math.PI / 2;   // 前 (-X) を +Z へ
    const info = {};
    for (const k of [1, 0, 2]) {
      const [w, d] = bucket[k], g = new THREE.BufferGeometry();
      g.setAttribute('position', new THREE.Float32BufferAttribute(w.P.concat(d.P), 3)); g.setAttribute('normal', new THREE.Float32BufferAttribute(w.N.concat(d.N), 3));
      g.addGroup(0, w.P.length / 3, 0); if (d.P.length) g.addGroup(w.P.length / 3, d.P.length / 3, 1);
      const me = new THREE.Mesh(g, d.P.length ? MAT : MAT[0]); me.name = NAME[k]; me.position.set(PIVOT[k][0] - ORIGIN[0], PIVOT[k][1] - ORIGIN[1], PIVOT[k][2] - ORIGIN[2]); root.add(me);
      info[NAME[k]] = (w.P.length + d.P.length) / 9;
    }
    const out = new THREE.Scene(); out.add(root); out.updateMatrixWorld(true);
    const buf = await new Promise((ok, ng) => new GLTFExporter().parse(out, ok, ng, { binary: true }));
    let s = ''; const u = new Uint8Array(buf); for (let i = 0; i < u.length; i += 0x8000) s += String.fromCharCode.apply(null, u.subarray(i, i + 0x8000)); return { b64: btoa(s), info };
  });
  fs.writeFileSync(process.argv[2], Buffer.from(res.b64, 'base64')); console.log(fs.statSync(process.argv[2]).size, 'bytes / 三角形:', JSON.stringify(res.info)); await b.close();
})();
