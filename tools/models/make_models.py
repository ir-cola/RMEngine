#!/usr/bin/env python3
"""「郵便屋と惑星」のタイトル画面用のモデルをコードで組み立てて .glb に書き出す。

    python3 tools/models/make_models.py [出力フォルダ]     (既定: tools/models/out)

出る物 (全部 Y が上・+Z が前・単位は m。原点はバイクの真下の地面で、5 つとも同じ原点に置けば組み上がる):
    bike_body.glb    バイクの本体 (車輪とアンテナは別)
    wheel_front.glb  前の車輪 (原点 = 車軸の中心。回すのは X 軸)   置く場所 = FRONT_AXLE
    wheel_rear.glb   後ろの車輪 (同上)                              置く場所 = REAR_AXLE
    antenna.glb      荷箱のアンテナと旗 (原点 = 根元。バネで揺らす用) 置く場所 = ANTENNA_BASE
    robot_ride.glb   乗った姿勢のロボット (骨は無い。姿勢は焼いてある)

エンジンの読み込み (space3d/runtime/Mesh.h) に合わせた決まり:
  - 頂点は 位置 + 法線 だけ (絵は使わない。色はマテリアルの baseColor)
  - 環境マップがまだ無く金属は暗い灰色になるので、metallic は低くしてある
"""
import json, math, struct, sys, os
import numpy as np

FRONT_AXLE = (0.0, 0.345, 0.74)
REAR_AXLE = (0.0, 0.345, -0.70)
ANTENNA_BASE = (0.13, 1.17, -0.88)


def srgb(hexstr, a=1.0):
    h = hexstr.lstrip('#')
    c = [int(h[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]
    lin = [x / 12.92 if x <= 0.04045 else ((x + 0.055) / 1.055) ** 2.4 for x in c]
    return lin + [a]


# 名前: (色, metallic, roughness, 発光の色 or None, 発光の強さ, 半透明か)
MATERIALS = {
    'shell':  (srgb('#e9edf0'), 0.05, 0.38, None, 0, False),   # 白い外装
    'dark':   (srgb('#1c1f26'), 0.20, 0.50, None, 0, False),   # 黒い骨組み
    'steel':  (srgb('#7d848e'), 0.25, 0.40, None, 0, False),
    'rubber': (srgb('#0d0e10'), 0.00, 0.92, None, 0, False),
    'post':   (srgb('#e8502a'), 0.05, 0.42, None, 0, False),   # 郵便の朱色
    'bag':    (srgb('#7a5233'), 0.00, 0.80, None, 0, False),   # 革のかばん
    'paper':  (srgb('#fbf7ea'), 0.00, 0.70, None, 0, False),   # 手紙
    'glow_c': (srgb('#0b2a30'), 0.00, 0.40, srgb('#5fe8ff'), 4.0, False),  # 水色の光 (目・ライン)
    'glow_h': (srgb('#30281a'), 0.00, 0.40, srgb('#fff1cf'), 6.0, False),  # ヘッドライト
    'glow_r': (srgb('#300a08'), 0.00, 0.40, srgb('#ff3b2a'), 4.0, False),  # テールランプ
    'glow_b': (srgb('#301808'), 0.00, 0.40, srgb('#ff9a3c'), 6.0, False),  # ブーストの噴き口
    'glass':  (srgb('#9fd8e8', 0.35), 0.00, 0.15, None, 0, True),          # 風よけ (半透明)
}


def rot_x(a):
    c, s = math.cos(a), math.sin(a)
    return np.array([[1, 0, 0, 0], [0, c, -s, 0], [0, s, c, 0], [0, 0, 0, 1]], float)


def rot_y(a):
    c, s = math.cos(a), math.sin(a)
    return np.array([[c, 0, s, 0], [0, 1, 0, 0], [-s, 0, c, 0], [0, 0, 0, 1]], float)


def rot_z(a):
    c, s = math.cos(a), math.sin(a)
    return np.array([[c, -s, 0, 0], [s, c, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]], float)


def move(x, y, z):
    m = np.eye(4)
    m[:3, 3] = (x, y, z)
    return m


def apply(m, p):
    p = np.asarray(p, float)
    return p @ m[:3, :3].T + m[:3, 3]


class Model:
    def __init__(self):
        self.parts = {}  # マテリアル -> [位置の表, 法線の表] (三角形ごとに 3 頂点)

    def _tri(self, mat, p, n):
        pos, nor = self.parts.setdefault(mat, ([], []))
        pos.extend(p)
        nor.extend(n)

    def flat(self, mat, pts, tris, center):
        """平らな面。表は center から外を向く (凸の形だけ)。"""
        pts = np.asarray(pts, float)
        center = np.asarray(center, float)
        for a, b, c in tris:
            pa, pb, pc = pts[a], pts[b], pts[c]
            g = np.cross(pb - pa, pc - pa)
            l = np.linalg.norm(g)
            if l < 1e-12:
                continue
            g /= l
            if np.dot(g, (pa + pb + pc) / 3 - center) < 0:
                pb, pc, g = pc, pb, -g
            self._tri(mat, [pa, pb, pc], [g, g, g])

    def smooth(self, mat, pts, nors, tris):
        """なめらかな面。表は頂点の法線の向きに合わせる。"""
        pts = np.asarray(pts, float)
        nors = np.asarray(nors, float)
        nors = nors / np.maximum(np.linalg.norm(nors, axis=1, keepdims=True), 1e-12)
        for a, b, c in tris:
            g = np.cross(pts[b] - pts[a], pts[c] - pts[a])
            if np.linalg.norm(g) < 1e-12:
                continue
            if np.dot(g, nors[a] + nors[b] + nors[c]) < 0:
                b, c = c, b
            self._tri(mat, [pts[a], pts[b], pts[c]], [nors[a], nors[b], nors[c]])

    # ---- 形 ----
    def hexa(self, mat, q0, q1):
        """2 枚の四角 (同じ回り順の 4 点ずつ) をつないだ 6 面の形。"""
        pts = np.array(list(q0) + list(q1), float)
        tris = [(0, 1, 2), (0, 2, 3), (4, 5, 6), (4, 6, 7)]
        for i in range(4):
            j = (i + 1) % 4
            tris += [(i, j, j + 4), (i, j + 4, i + 4)]
        self.flat(mat, pts, tris, pts.mean(axis=0))

    def box(self, mat, size, m=None, at=None):
        sx, sy, sz = (s / 2 for s in size)
        q0 = [(-sx, -sy, -sz), (sx, -sy, -sz), (sx, sy, -sz), (-sx, sy, -sz)]
        q1 = [(-sx, -sy, sz), (sx, -sy, sz), (sx, sy, sz), (-sx, sy, sz)]
        if m is None:
            m = move(*at) if at is not None else np.eye(4)
        self.hexa(mat, apply(m, q0), apply(m, q1))

    def cyl(self, mat, p0, p1, r0, r1=None, n=16, caps=True):
        """p0 から p1 への円柱 (r1 を渡すと先が細い・太い)。"""
        p0, p1 = np.asarray(p0, float), np.asarray(p1, float)
        r1 = r0 if r1 is None else r1
        ax = p1 - p0
        ax /= np.linalg.norm(ax)
        u = np.cross(ax, (0, 1, 0) if abs(ax[1]) < 0.9 else (1, 0, 0))
        u /= np.linalg.norm(u)
        v = np.cross(ax, u)
        pts, nors, tris = [], [], []
        for i in range(n):
            a = 2 * math.pi * i / n
            d = math.cos(a) * u + math.sin(a) * v
            pts += [p0 + d * r0, p1 + d * r1]
            nors += [d, d]
        for i in range(n):
            j = (i + 1) % n
            tris += [(2 * i, 2 * j, 2 * j + 1), (2 * i, 2 * j + 1, 2 * i + 1)]
        self.smooth(mat, pts, nors, tris)
        if caps:
            for end, c, r, nrm in ((0, p0, r0, -ax), (1, p1, r1, ax)):
                if r <= 1e-6:
                    continue
                ring = [pts[2 * i + end] for i in range(n)]
                self.smooth(mat, [c] + ring, [nrm] * (n + 1), [(0, 1 + i, 1 + (i + 1) % n) for i in range(n)])

    def ball(self, mat, c, r, scale=(1, 1, 1), n=14, m=None):
        c = np.asarray(c, float)
        sc = np.asarray(scale, float)
        pts, nors, tris = [], [], []
        rows = n // 2
        for i in range(rows + 1):
            t = math.pi * i / rows
            for j in range(n):
                a = 2 * math.pi * j / n
                d = np.array([math.sin(t) * math.cos(a), math.cos(t), math.sin(t) * math.sin(a)])
                pts.append(d * r * sc)
                nors.append(d / sc)
        for i in range(rows):
            for j in range(n):
                k = (j + 1) % n
                a, b, c2, d2 = i * n + j, i * n + k, (i + 1) * n + j, (i + 1) * n + k
                tris += [(a, b, d2), (a, d2, c2)]
        pts, nors = np.array(pts), np.array(nors)
        if m is not None:
            pts = pts @ m[:3, :3].T
            nors = nors @ m[:3, :3].T
        self.smooth(mat, pts + c, nors, tris)

    def tire(self, mat, radius, half_width, thick, n=32, k=12):
        """X 軸のまわりのタイヤ (角の丸い断面を回した輪)。原点が中心。"""
        rc = radius - thick
        prof = []
        for i in range(k):
            a = 2 * math.pi * i / k
            ca, sa = math.cos(a), math.sin(a)
            e = 0.5  # 小さいほど四角い
            prof.append((rc + thick * math.copysign(abs(ca) ** e, ca), half_width * math.copysign(abs(sa) ** e, sa)))
        pts, nors, tris = [], [], []
        for i in range(n):
            a = 2 * math.pi * i / n
            dy, dz = math.cos(a), math.sin(a)
            for r, x in prof:
                pts.append((x, r * dy, r * dz))
                nors.append((x / half_width * 0.6, (r - rc) / thick * dy, (r - rc) / thick * dz))
        for i in range(n):
            i2 = (i + 1) % n
            for j in range(k):
                j2 = (j + 1) % k
                a, b, c, d = i * k + j, i * k + j2, i2 * k + j, i2 * k + j2
                tris += [(a, b, d), (a, d, c)]
        self.smooth(mat, pts, nors, tris)

    def limb(self, mat, a, b, r, r1=None, joint=None, jr=None):
        self.cyl(mat, a, b, r, r1, n=12)
        if joint:
            self.ball(joint, a, jr or r * 1.25, n=10)

    def merge(self, other, m=None):
        for mat, (pos, nor) in other.parts.items():
            p, n = np.array(pos), np.array(nor)
            if m is not None:
                p = apply(m, p)
                n = n @ m[:3, :3].T
            mp, mn = self.parts.setdefault(mat, ([], []))
            mp.extend(p)
            mn.extend(n)

    def moved(self, m):
        out = Model()
        out.merge(self, m)
        return out

    def triangles(self):
        return sum(len(p) for p, _ in self.parts.values()) // 3

    # ---- .glb ----
    def write_glb(self, path, name):
        blob = bytearray()
        views, accessors, prims, mats = [], [], [], []

        def add(arr, target, kind, with_bounds=False):
            data = arr.tobytes()
            views.append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': len(data), 'target': target})
            blob.extend(data)
            while len(blob) % 4:
                blob.append(0)
            acc = {'bufferView': len(views) - 1, 'componentType': 5126 if arr.dtype == np.float32 else 5125,
                   'count': int(arr.shape[0]), 'type': kind}
            if with_bounds:
                acc['min'] = [float(x) for x in arr.min(axis=0)]
                acc['max'] = [float(x) for x in arr.max(axis=0)]
            accessors.append(acc)
            return len(accessors) - 1

        used_ext = False
        for mat, (pos, nor) in self.parts.items():
            p = np.array(pos, np.float32)
            n = np.array(nor, np.float32)
            n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
            # 同じ位置と法線の頂点を 1 つにまとめる
            key = np.round(np.hstack([p, n]), 5)
            uniq, inverse = np.unique(key, axis=0, return_inverse=True)
            p2, n2 = uniq[:, :3].astype(np.float32), uniq[:, 3:].astype(np.float32)
            idx = inverse.reshape(-1).astype(np.uint32)
            color, metal, rough, emis, strength, blend = MATERIALS[mat]
            m = {'name': mat, 'pbrMetallicRoughness': {'baseColorFactor': color, 'metallicFactor': metal, 'roughnessFactor': rough}}
            if emis:
                m['emissiveFactor'] = emis[:3]
                m['extensions'] = {'KHR_materials_emissive_strength': {'emissiveStrength': strength}}
                used_ext = True
            if blend:
                m['alphaMode'] = 'BLEND'
                m['doubleSided'] = True
            mats.append(m)
            prims.append({'attributes': {'POSITION': add(p2, 34962, 'VEC3', True), 'NORMAL': add(n2, 34962, 'VEC3')},
                          'indices': add(idx, 34963, 'SCALAR'), 'material': len(mats) - 1, 'mode': 4})
        doc = {'asset': {'version': '2.0', 'generator': 'RM Engine tools/models/make_models.py'},
               'scene': 0, 'scenes': [{'nodes': [0]}], 'nodes': [{'name': name, 'mesh': 0}],
               'meshes': [{'name': name, 'primitives': prims}], 'materials': mats,
               'accessors': accessors, 'bufferViews': views, 'buffers': [{'byteLength': len(blob)}]}
        if used_ext:
            doc['extensionsUsed'] = ['KHR_materials_emissive_strength']
        js = json.dumps(doc, separators=(',', ':')).encode('utf-8')
        js += b' ' * ((4 - len(js) % 4) % 4)
        with open(path, 'wb') as f:
            f.write(struct.pack('<4sII', b'glTF', 2, 12 + 8 + len(js) + 8 + len(blob)))
            f.write(struct.pack('<I4s', len(js), b'JSON') + js)
            f.write(struct.pack('<I4s', len(blob), b'BIN\0') + bytes(blob))


def quad_x(z, y0, y1, hw0, hw1=None):
    """z の位置の四角 (下の幅 hw0・上の幅 hw1 の半分)。"""
    hw1 = hw0 if hw1 is None else hw1
    return [(-hw0, y0, z), (hw0, y0, z), (hw1, y1, z), (-hw1, y1, z)]


def make_wheel(half_width):
    m = Model()
    R = 0.345
    m.tire('rubber', R, half_width, 0.055)
    w = half_width
    m.cyl('steel', (-w * 0.80, 0, 0), (w * 0.80, 0, 0), 0.262, n=28)   # リム
    m.cyl('glow_c', (-w * 0.86, 0, 0), (w * 0.86, 0, 0), 0.205, n=28)  # 光る輪
    m.cyl('dark', (-w * 0.92, 0, 0), (w * 0.92, 0, 0), 0.178, n=28)    # 内側の円盤
    m.cyl('shell', (-w * 1.05, 0, 0), (w * 1.05, 0, 0), 0.07, n=16)    # 車軸のふた
    for i in range(5):  # スポーク (回っているのが見えるように)
        a = 2 * math.pi * i / 5
        m.box('dark', (w * 1.90, 0.045, 0.20), m=rot_x(a) @ move(0, 0, 0.165))
    return m


def make_bike():
    m = Model()
    fa, ra = np.array(FRONT_AXLE), np.array(REAR_AXLE)
    # 下の箱 (電池)
    m.hexa('dark', quad_x(-0.36, 0.26, 0.62, 0.13), quad_x(0.34, 0.24, 0.66, 0.14))
    m.box('glow_c', (0.292, 0.03, 0.50), at=(0, 0.47, -0.02))             # 横の光るライン
    m.box('steel', (0.30, 0.10, 0.30), at=(0, 0.36, -0.02))               # 冷やす板
    # 上の外装 (前へ上がる)
    m.hexa('shell', quad_x(-0.22, 0.62, 0.80, 0.13, 0.11), quad_x(0.42, 0.66, 1.00, 0.17, 0.13))
    m.hexa('post', quad_x(-0.22, 0.80, 0.815, 0.06), quad_x(0.42, 1.00, 1.015, 0.07))   # 背の朱色の帯
    # 鼻先とヘッドライト
    m.hexa('shell', quad_x(0.42, 0.66, 1.00, 0.17, 0.13), quad_x(0.86, 0.84, 0.97, 0.09, 0.07))
    m.hexa('glow_h', quad_x(0.86, 0.855, 0.955, 0.075, 0.06), quad_x(0.875, 0.865, 0.945, 0.06, 0.05))
    m.hexa('dark', quad_x(0.50, 0.60, 0.66, 0.15), quad_x(0.84, 0.80, 0.84, 0.08))      # あごの下
    # 風よけ (半透明)
    m.hexa('glass', [(-0.12, 1.00, 0.44), (0.12, 1.00, 0.44), (0.09, 1.22, 0.30), (-0.09, 1.22, 0.30)],
           [(-0.12, 1.00, 0.455), (0.12, 1.00, 0.455), (0.09, 1.22, 0.315), (-0.09, 1.22, 0.315)])
    # 座る所と後ろ
    m.hexa('rubber', quad_x(-0.62, 0.80, 0.86, 0.12), quad_x(-0.18, 0.78, 0.84, 0.13))
    m.hexa('shell', quad_x(-1.06, 0.80, 0.86, 0.07), quad_x(-0.22, 0.62, 0.80, 0.13, 0.12))
    m.hexa('glow_r', quad_x(-1.075, 0.81, 0.85, 0.06), quad_x(-1.06, 0.805, 0.855, 0.065))
    # 荷箱 (郵便の箱) とふた
    m.box('shell', (0.42, 0.26, 0.44), at=(0, 1.00, -0.84))
    m.box('post', (0.44, 0.05, 0.46), at=(0, 1.145, -0.84))
    m.box('glow_c', (0.43, 0.02, 0.45), at=(0, 1.105, -0.84))
    for sx in (-1, 1):  # 箱の横の 〒
        x = sx * 0.213
        m.box('post', (0.01, 0.028, 0.16), at=(x, 1.055, -0.84))
        m.box('post', (0.01, 0.028, 0.16), at=(x, 1.005, -0.84))
        m.box('post', (0.01, 0.10, 0.03), at=(x, 0.945, -0.84))
    m.box('dark', (0.20, 0.03, 0.40), at=(0, 0.862, -0.84))               # 箱の台
    # 前のフォークとハンドル
    for sx in (-1, 1):
        m.cyl('steel', fa + (sx * 0.125, 0, 0), (sx * 0.10, 0.97, 0.50), 0.028, n=10)
        m.cyl('shell', fa + (sx * 0.125, 0.10, -0.035), (sx * 0.115, 0.56, -0.19 + 0.74), 0.042, n=10)
        m.cyl('dark', (sx * 0.10, 1.03, 0.46), (sx * 0.34, 1.05, 0.40), 0.018, n=10)
        m.cyl('rubber', (sx * 0.24, 1.042, 0.425), (sx * 0.36, 1.052, 0.395), 0.026, n=10)
        # 後ろの腕
        m.cyl('steel', ra + (sx * 0.155, 0, 0), (sx * 0.13, 0.44, -0.20), 0.032, n=10)
        m.cyl('dark', ra + (sx * 0.155, 0, 0), (sx * 0.11, 0.80, -0.70), 0.020, n=10)
        # ブーストの筒と噴き口
        m.cyl('dark', (sx * 0.17, 0.66, -0.34), (sx * 0.19, 0.72, -0.98), 0.036, 0.048, n=14)
        m.cyl('glow_b', (sx * 0.19, 0.72, -0.981), (sx * 0.19, 0.721, -0.993), 0.040, 0.034, n=14)
        # 足を置く棒
        m.cyl('steel', (sx * 0.13, 0.40, -0.10), (sx * 0.25, 0.40, -0.10), 0.016, n=8)
    m.cyl('dark', (-0.10, 0.99, 0.49), (0.10, 0.99, 0.49), 0.03, n=10)
    m.box('dark', (0.16, 0.05, 0.10), at=(0, 1.035, 0.45))                # 計器
    m.box('glow_c', (0.12, 0.012, 0.06), m=move(0, 1.064, 0.445) @ rot_x(-0.3))
    # 前の泥よけ
    m.hexa('shell', [(-0.07, 0.70, 0.56), (0.07, 0.70, 0.56), (0.07, 0.725, 0.56), (-0.07, 0.725, 0.56)],
           [(-0.07, 0.715, 0.90), (0.07, 0.715, 0.90), (0.07, 0.74, 0.90), (-0.07, 0.74, 0.90)])
    return m


def make_antenna():
    m = Model()
    m.cyl('dark', (0, 0, 0), (0, 0.05, 0), 0.022, n=10)
    m.cyl('steel', (0, 0.05, 0), (0, 0.95, 0), 0.007, 0.004, n=8)
    m.ball('glow_c', (0, 0.96, 0), 0.02, n=10)
    # 旗 (薄い板。後ろへなびく)
    m.hexa('post', [(-0.004, 0.72, 0), (0.004, 0.72, 0), (0.004, 0.90, 0), (-0.004, 0.90, 0)],
           [(-0.004, 0.79, -0.30), (0.004, 0.79, -0.30), (0.004, 0.83, -0.30), (-0.004, 0.83, -0.30)])
    return m


# ロボットの姿勢: 形は 1 つ (make_robot) で、関節の位置だけを姿勢ごとに変える
#   lean: 胴を前へ倒す角 / pelvis: 腰の位置 / elbow・hand・knee・foot: 右 (x が +) の位置 (左は x を反転) / foot_tilt: 足の先を上げる角 / bag: かばんの位置
POSE_RIDE = dict(lean=math.radians(24), pelvis=(0, 0.93, -0.36), elbow=(0.30, 1.12, 0.16), hand=(0.30, 1.075, 0.415),
                 knee=(0.205, 0.80, 0.10), foot=(0.20, 0.46, -0.08), foot_tilt=0.12, bag=(-0.265, 0.92, -0.40))      # 乗った姿勢。バイクと同じ原点
POSE_STAND = dict(lean=0.0, pelvis=(0, 0.89, 0.0), elbow=(0.275, 1.03, -0.02), hand=(0.285, 0.78, 0.04),
                  knee=(0.112, 0.49, 0.025), foot=(0.118, 0.085, -0.02), foot_tilt=0.0, bag=(-0.265, 0.86, -0.03))    # まっすぐ立った姿勢。原点は足元の地面・+Z を向く


def make_robot(pose):
    m = Model()
    lean = pose['lean']
    pelvis = np.array(pose['pelvis'])
    T = move(*pelvis) @ rot_x(lean)             # 胴の空間 (y = 背骨に沿って上)

    def tp(x, y, z):
        return apply(T, (x, y, z))

    # 腰と胴
    m.box('dark', (0.25, 0.13, 0.19), m=T @ move(0, 0.0, 0))
    m.cyl('steel', tp(0, 0.05, 0), tp(0, 0.13, 0), 0.06, n=12)
    q0 = [tp(-0.12, 0.12, -0.085), tp(0.12, 0.12, -0.085), tp(0.12, 0.12, 0.085), tp(-0.12, 0.12, 0.085)]
    q1 = [tp(-0.20, 0.44, -0.11), tp(0.20, 0.44, -0.11), tp(0.20, 0.44, 0.12), tp(-0.20, 0.44, 0.12)]
    m.hexa('shell', q0, q1)
    m.box('post', (0.30, 0.035, 0.235), m=T @ move(0, 0.455, 0.005))       # 肩の朱色の帯
    m.box('glow_c', (0.09, 0.05, 0.012), m=T @ move(0, 0.33, 0.118) @ rot_x(-0.09))   # 胸の光
    m.box('dark', (0.22, 0.20, 0.07), m=T @ move(0, 0.29, -0.125))         # 背中の箱
    m.box('glow_c', (0.14, 0.015, 0.075), m=T @ move(0, 0.34, -0.127))
    # 首と頭 (頭は胴の半分だけ前へ倒す)
    m.cyl('steel', tp(0, 0.46, 0.0), tp(0, 0.54, 0.01), 0.04, n=10)
    hc = tp(0, 0.67, 0.03)
    H = move(*hc) @ rot_x(lean * 0.3)

    def hp(x, y, z):
        return apply(H, (x, y, z))

    m.ball('shell', hc, 0.165, scale=(1.0, 0.86, 1.0), n=18, m=H)
    m.box('dark', (0.25, 0.085, 0.10), m=H @ move(0, 0.0, 0.115))          # 目の帯
    m.cyl('glow_c', hp(0.0, 0.0, 0.160), hp(0.0, 0.0, 0.170), 0.032, n=16)  # 1 つ目
    m.cyl('dark', hp(0.0, 0.0, 0.150), hp(0.0, 0.0, 0.166), 0.044, n=16)
    for sx in (-1, 1):
        m.cyl('steel', hp(sx * 0.15, -0.01, 0), hp(sx * 0.185, -0.01, 0), 0.055, n=14)   # 耳の円盤
        m.cyl('glow_c', hp(sx * 0.185, -0.01, 0), hp(sx * 0.19, -0.01, 0), 0.014, n=12)
    m.cyl('steel', hp(0.17, 0.0, -0.02), hp(0.19, 0.24, -0.06), 0.006, n=6)   # 耳のアンテナ
    m.ball('glow_c', hp(0.19, 0.25, -0.06), 0.014, n=8)
    # 郵便屋の帽子
    m.cyl('post', hp(0, 0.095, 0), hp(0, 0.165, -0.005), 0.150, 0.172, n=20)
    m.cyl('dark', hp(0, 0.088, 0), hp(0, 0.100, 0), 0.154, n=20)
    m.box('dark', (0.24, 0.014, 0.12), m=H @ move(0, 0.092, 0.175) @ rot_x(0.16))   # つば
    m.box('paper', (0.05, 0.035, 0.01), m=H @ move(0, 0.132, 0.160))        # 帽子の印
    # 腕 (上は細く黒・下は太く白)
    for sx in (-1, 1):
        sh = tp(sx * 0.235, 0.40, 0.0)
        hand = np.array(pose['hand']) * (sx, 1, 1)
        el = np.array(pose['elbow']) * (sx, 1, 1)
        m.ball('steel', sh, 0.058, n=12)
        m.limb('dark', sh, el, 0.030)
        m.ball('steel', el, 0.040, n=10)
        m.limb('shell', el + (hand - el) * 0.12, el + (hand - el) * 0.88, 0.046, 0.040)
        m.ball('dark', hand, 0.048, n=10)
        # 脚
        hip = tp(sx * 0.105, -0.02, 0.02)
        knee = np.array(pose['knee']) * (sx, 1, 1)
        foot = np.array(pose['foot']) * (sx, 1, 1)
        ft = pose['foot_tilt']
        m.ball('steel', hip, 0.060, n=12)
        m.limb('dark', hip, knee, 0.036)
        m.ball('steel', knee, 0.048, n=10)
        m.limb('shell', knee + (foot - knee) * 0.10, foot, 0.054, 0.046)
        m.box('dark', (0.095, 0.07, 0.22), m=move(foot[0], foot[1] - 0.025, foot[2] + 0.05) @ rot_x(ft))
        m.box('post', (0.097, 0.03, 0.08), m=move(foot[0], foot[1] - 0.012, foot[2] + 0.125) @ rot_x(ft))
    # かばん (左の腰) と手紙、たすき
    bag = np.array(pose['bag'])
    B = move(*bag) @ rot_x(lean * 0.4)
    m.box('bag', (0.10, 0.24, 0.30), m=B)
    m.box('post', (0.108, 0.10, 0.31), m=B @ move(0, 0.075, 0))            # ふた
    m.box('steel', (0.112, 0.03, 0.04), m=B @ move(0, 0.03, 0))            # 留め金
    m.box('paper', (0.015, 0.12, 0.18), m=B @ move(0.0, 0.14, -0.02) @ rot_x(0.2))
    m.box('paper', (0.015, 0.12, 0.18), m=B @ move(0.022, 0.12, 0.03) @ rot_x(-0.15))
    strap = [apply(B, (0, 0.12, 0.10)), tp(-0.19, 0.20, 0.125), tp(0.10, 0.44, 0.135), tp(0.16, 0.475, 0.0),
             tp(0.10, 0.44, -0.125), tp(-0.19, 0.20, -0.12), apply(B, (0, 0.12, -0.10))]
    for a, b in zip(strap, strap[1:]):
        m.cyl('bag', a, b, 0.014, n=6)
    return m


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), 'out')
    os.makedirs(out, exist_ok=True)
    models = {
        'bike_body': make_bike(),
        'wheel_front': make_wheel(0.085),
        'wheel_rear': make_wheel(0.115),
        'antenna': make_antenna(),
        'robot_ride': make_robot(POSE_RIDE),
        'robot_stand': make_robot(POSE_STAND),
    }
    for name, m in models.items():
        m.write_glb(os.path.join(out, name + '.glb'), name)
        print(f'{name}.glb  三角形 {m.triangles()}')
    with open(os.path.join(out, 'placement.json'), 'w', encoding='utf-8') as f:
        json.dump({'note': 'Y up, +Z forward, meters. Put every model under one parent at these local positions.',
                   'bike_body': [0, 0, 0], 'robot_ride': [0, 0, 0], 'wheel_front': list(FRONT_AXLE),
                   'wheel_rear': list(REAR_AXLE), 'antenna': list(ANTENNA_BASE)}, f, indent=2)


if __name__ == '__main__':
    main()
