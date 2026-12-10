# ロゴ全体をベクターで描き直す。
#   白い形を取り出す → 輪郭をたどる → 角を見つける → 角の間を「直線」か「なめらかな曲線」に引き直す → SVG に書く
#   python3 redraw_logo.py 綴りを直した絵.png バイクの絵の頭(…_normal.png と …_id.png の前の部分) 出力.svg
import sys, math
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageChops

SRC, BIKE, OUT = sys.argv[1:4]
S = 2                                   # 輪郭をたどる倍率 (座標は最後に 1 倍へ戻す)
BIKE_CX, BIKE_CY, BIKE_W, BIKE_ROT = 468, 544, 276, 0   # ROT: 下の輪の線の傾きに合わせて後ろを上げる (度)

im = Image.open(SRC).convert('RGBA')
W, H = im.size
a = np.array(im).astype(float)

# --- 1. 白い形 (文字・線・星・帯) ---
soft = np.clip((a[..., :3].min(axis=2) - 70) / 60, 0, 1) * (a[..., 3] / 255)
soft = Image.fromarray((soft * 255).astype(np.uint8))
Zc = lambda pts: [(x / 2 + 40, y / 2 + 380) for x, y in pts]
d = ImageDraw.Draw(soft)
d.polygon(Zc([(608,505),(636,452),(698,396),(788,330),(868,294),(940,278),(990,286),(1004,304),(1078,286),(1128,304),
              (1064,350),(1014,404),(994,454),(942,484),(890,476),(820,506),(762,534),(712,548),(660,560),(622,556),(606,532)]), fill=0)   # 元の乗り物
d.polygon(Zc([(745,503),(905,476),(905,508),(765,538)]), fill=0)
d.polygon(Zc([(340,500),(650,486),(650,556),(520,565),(340,567)]), fill=0)                 # 輪の線の始まりの細かいすじ
d.rectangle([0, 386, W, 405], fill=0)                                                      # 横の長い線 (後で描き直す)
for box in ([55, 402, 205, 438], [765, 402, 897, 447], [1880, 403, 2050, 466]):            # 斜めの帯 3 組 (後で描き直す)
    d.rectangle(box, fill=0)
# 下の輪の線 (P から左下へ) は、測った点を通るなめらかな式の曲線で描き直す (元の線は細かく波打っているため)
SW_X = np.array([118, 160, 200, 240, 300, 360, 400, 440, 470, 520, 560, 600, 640, 680, 720, 760, 800, 840, 880, 912], float)
SW_BOT = np.array([674.5, 676.6, 678, 679, 677.5, 675, 672, 667, 662.5, 653, 644, 634, 623, 611, 597, 582, 567, 549, 531, 517], float)   # 下の辺の高さ
SW_THK = np.array([0, 2.2, 4, 5.6, 8, 9.8, 11, 11.7, 12, 12, 12, 11.5, 11, 10.3, 9.6, 8.8, 8, 7.2, 6.4, 6], float)                       # 太さ
sw_bot = np.poly1d(np.polyfit(SW_X, SW_BOT, 5))
sw_thk = np.poly1d(np.polyfit(SW_X, SW_THK, 4))
sw_x = np.linspace(118, 914, 400)
sw_lo = [(x, sw_bot(x)) for x in sw_x]
sw_hi = [(x, sw_bot(x) - max(0.0, sw_thk(x) * min(1.0, (x - 118) / 30))) for x in sw_x]
d.polygon([(100, 700), (100, 650)] + [(x, y - 14) for x, y in sw_hi[::8] if x < 896] + [(896, 540)] + [(x, y + 8) for x, y in sw_lo[::8] if x < 896][::-1], fill=0)   # 元の線を消す
# 上の輪の線の左はし (STEL の右上に刺さる所) も、先へ細くとがらせる
UL = lambda x: -0.3697 * x + 678.97                                                       # 線の中心の式 (綴りを直したときに測った)
UL_TIP, UL_FULL = 1128, 1330                                                               # とがった先・元の太さに戻る所
d.polygon([(UL_TIP - 8, UL(UL_TIP - 8) - 7), (UL_FULL, UL(UL_FULL) - 7), (UL_FULL, UL(UL_FULL) + 7), (UL_TIP - 8, UL(UL_TIP - 8) + 7)], fill=0)
ul_x = np.linspace(UL_TIP, UL_FULL + 6, 60)
ul_h = [1.65 * min(1.0, (x - UL_TIP) / (UL_FULL - UL_TIP)) ** 0.8 for x in ul_x]            # 太さの半分
d.rectangle([947, 493, 976, 508], fill=0)
# 上の輪の線の右下のはし (星の所) も描き直す: 元は星の下の先にぶつかって終わる。少し右へずらして星の先をよけ、横の長い線を下へ突き抜けて細く終わらせる
UR_Y = np.array([228, 244, 260, 276, 292, 308, 324, 340, 356, 364, 372], float)             # 元の線の中心 (測った)
UR_X = np.array([2072, 2062, 2050, 2038, 2024.5, 2010.5, 1995, 1979.5, 1963, 1955, 1950], float)
sa = np.array(soft); yy, xx = np.mgrid[0:H, 0:W]
old = (yy >= 228) & (yy <= 372) & (np.abs(xx - np.interp(yy, UR_Y, UR_X)) <= 8) & ((yy < 320) | (yy > 331)) & (xx > 1958)   # 星の右の腕 (y 320〜331) は残す
old |= (yy >= 338) & (yy <= 386) & (xx > 1955.5 - (yy - 340) * 0.3) & (xx < 1985)   # 星の下の腕の右に残る、元の線のくっついた所
sa[old] = 0
soft = Image.fromarray(sa); d = ImageDraw.Draw(soft)
# 星の下の腕も描き直す: 元は先が左へ曲がって横の線にくっついていた。まっすぐ下へ、鋭くとがらせる
d.rectangle([1912, 341, 1958, 391], fill=0)
ST_L = [(1925.5, 338), (1929.5, 350), (1933, 362), (1936, 373), (1938.6, 383), (1940.3, 391.5)]   # 左の辺 (少し内へ反る)。右の辺は x = 1940.3 で折り返した形
# 星の右の腕も描き直す: 元の輪の線が横切っていた所にこぶと段が残り、上下の辺が線の左右でずれて見えていた
d.rectangle([1956, 298, 2162, 346], fill=0)
ST_R = [(1953, 311.2), (1964, 314.5), (1980, 317.5), (2000, 319.6), (2030, 321), (2060, 321.7), (2100, 322.8), (2140, 324), (2157, 324.6)]   # 上の辺 (測った点をならした)。下の辺は y = 324.6 で折り返した形
star_arm = ST_R + [(x, 2 * 324.6 - y) for x, y in ST_R[-2::-1]]
star_leg = ST_L + [(2 * 1940.3 - x, y) for x, y in ST_L[-2::-1]]
UR_P0, UR_P1, UR_P2 = np.array([2072, 228.0]), np.array([2019.2, 322.3]), np.array([1962, 403.0])   # 2 次のベジェ曲線: 元の線の向きのまま始まり、星の先の右を通って横の線の下で終わる
ur_t = np.linspace(0, 1, 80)
ur_c = [(1 - t) ** 2 * UR_P0 + 2 * t * (1 - t) * UR_P1 + t * t * UR_P2 for t in ur_t]
ur_h = [(4.2 - 1.6 * t) if t < 0.9 else (4.2 - 1.44) * (1 - t) / 0.1 for t in ur_t]          # 太さの半分 (横向き)。最後の 1 割で先へとがる
pb = (880, 410, 1010, 570)                                                                 # P を横切る細い暗い線を埋める
soft.paste(soft.crop(pb).filter(ImageFilter.MaxFilter(9)).filter(ImageFilter.MinFilter(9)), pb[:2])
soft = soft.filter(ImageFilter.MaxFilter(5)).filter(ImageFilter.MinFilter(5))             # 文字の中の小さな暗い点を埋める
big = soft.resize((W * S, H * S), Image.BICUBIC).filter(ImageFilter.GaussianBlur(0.6 * S))
white = big.point(lambda v: 255 if v >= 128 else 0)
ImageDraw.Draw(white).polygon([(x * S, y * S) for x, y in sw_lo + sw_hi[::-1]], fill=255)
ImageDraw.Draw(white).polygon([(x * S, y * S) for x, y in star_leg], fill=255)
ImageDraw.Draw(white).polygon([(x * S, y * S) for x, y in star_arm], fill=255)
ImageDraw.Draw(white).polygon([((c[0] - h) * S, c[1] * S) for c, h in zip(ur_c, ur_h)] + [((c[0] + h) * S, c[1] * S) for c, h in zip(ur_c, ur_h)][::-1], fill=255)
ImageDraw.Draw(white).polygon([(x * S, (UL(x) - h) * S) for x, h in zip(ul_x, ul_h)] + [(x * S, (UL(x) + h) * S) for x, h in zip(ul_x, ul_h)][::-1], fill=255)

# --- 2. バイク: 白い塗りに、影の面と面の折れ目だけ黒く抜く (元の試作の車と同じ「一部の輪郭だけ」の調子) ---
nrm = np.array(Image.open(BIKE + '_normal.png').convert('RGBA')).astype(float)
idp = np.array(Image.open(BIKE + '_id.png').convert('RGBA')).astype(int)
inside = nrm[..., 3] > 0
LIGHT = np.array((0.5, 0.6, 0.5)); LIGHT /= np.linalg.norm(LIGHT)       # 見る向きでの光 (右上の手前から)
shade = (nrm[..., :3] / 255 * 2 - 1) @ LIGHT                            # 面の明るさ (法線の色 → 法線 → 光との内積)
dark = (idp[..., 0] > 200) & (idp[..., 1] < 60) & (idp[..., 2] < 60)    # 黒い部品 (風よけ・座る所・タイヤの溝)
pyr_ = (idp[..., 0] < 10) & (idp[..., 1] > 245) & (idp[..., 2] > 50) & (idp[..., 2] < 80)   # 尾の先 (影でも白・タンク〜尾との境に線を引かない)
lit_ = (idp[..., 0] < 10) & (idp[..., 1] > 245) & (idp[..., 2] < 80)   # 影になっても白く塗る部品 (前のカウル・尾の先)
top_ = (np.abs(idp[..., :3] - np.array([0x30, 0xff, 0xa0])).sum(-1) < 12)     # タンク・座る所・尾・泥よけ
one_ = (np.abs(idp[..., :3] - np.array([0x30, 0xa0, 0xff])).sum(-1) < 12)     # 車体と後輪の腕 (1 つの部品として扱う。間に折れ目の線を引かない)
crease = np.zeros(inside.shape, bool)                                   # 明るさが大きく変わる折れ目
for ax in (0, 1):
    df = (np.abs(np.diff(shade, axis=ax)) > 0.25) & (np.diff(inside.astype(int), axis=ax) == 0)
    df &= ~((one_[:-1] & one_[1:]) if ax == 0 else (one_[:, :-1] & one_[:, 1:]))
    if ax == 0: crease[:-1] |= df
    else: crease[:, :-1] |= df
sl_a = {0: np.s_[:-1], 1: np.s_[:, :-1]}; sl_b = {0: np.s_[1:], 1: np.s_[:, 1:]}
# 部品の境にも線を引く (同じ明るさの白い部品が重なると折れ目が出ず、形が溶けてしまうため。例: 車輪の横の面の上の腕)
for ax in (0, 1):
    a_, b_ = (idp[:-1], idp[1:]) if ax == 0 else (idp[:, :-1], idp[:, 1:])
    df = (np.abs(a_[..., :3] - b_[..., :3]).sum(-1) > 24) & (a_[..., 3] > 128) & (b_[..., 3] > 128) & ~((pyr_[sl_a[ax]] & top_[sl_b[ax]]) | (top_[sl_a[ax]] & pyr_[sl_b[ax]]))
    df &= ~((one_[sl_a[ax]] & top_[sl_b[ax]]) | (top_[sl_a[ax]] & one_[sl_b[ax]]))   # 車体と上の部品 (タンク〜尾) の間には線を引かない
    if ax == 0: crease[:-1] |= df
    else: crease[:, :-1] |= df
gp = Image.fromarray((crease * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(13))
bm = Image.fromarray(((inside & ~dark & ((shade > 0.3) | lit_) & (np.array(gp) == 0)) * 255).astype(np.uint8))
sm = Image.fromarray((inside * 255).astype(np.uint8))
sm = sm.crop(sm.getbbox())
bm = bm.crop(Image.fromarray((inside * 255).astype(np.uint8)).getbbox())
def pad(im):
    o = Image.new("L", (im.width + 16, im.height + 16), 0); o.paste(im, (8, 8)); return o
bm, sm = pad(bm), pad(sm)               # バイクは描いた大きさのまま (小さくする前) でたどる。小さくしてからたどると円がゆがむ
BIKE_K = BIKE_W * S / (bm.width - 16)   # たどった線をロゴの大きさへ縮める倍率

def trace(white, min_area=200):
    # --- 3. 輪郭をたどる (画素の辺をつないで閉じた輪にする。中が右側) ---
    m = np.pad(np.array(white) > 0, 1)
    edges = {}
    def add(p, q):
        edges.setdefault(p, []).append(q)
    ys, xs = np.nonzero(m[1:, :] & ~m[:-1, :])          # 上の辺: 左 → 右
    for y, x in zip(ys + 1, xs): add((x, y), (x + 1, y))
    ys, xs = np.nonzero(m[:-1, :] & ~m[1:, :])          # 下の辺: 右 → 左
    for y, x in zip(ys, xs): add((x + 1, y + 1), (x, y + 1))
    ys, xs = np.nonzero(m[:, 1:] & ~m[:, :-1])          # 左の辺: 下 → 上
    for y, x in zip(ys, xs + 1): add((x, y + 1), (x, y))
    ys, xs = np.nonzero(m[:, :-1] & ~m[:, 1:])          # 右の辺: 上 → 下
    for y, x in zip(ys, xs): add((x + 1, y), (x + 1, y + 1))
    loops = []
    while edges:
        start = next(iter(edges))
        p, prev, loop = start, None, []
        while True:
            outs = edges[p]
            if len(outs) == 1 or prev is None:
                q = outs.pop(0)
            else:                                        # 斜めに接する所: 右へ曲がる方 (つながない)
                dx, dy = p[0] - prev[0], p[1] - prev[1]
                outs.sort(key=lambda t: -(dx * (t[1] - p[1]) - dy * (t[0] - p[0])))
                q = outs.pop(0)
            if not outs: del edges[p]
            loop.append(p)
            prev, p = p, q
            if p == start: break
        loops.append(np.array(loop, float) - 1)          # 余白の 1 を戻す

    def area(P):
        x, y = P[:, 0], P[:, 1]
        return 0.5 * abs(np.dot(x, np.roll(y, -1)) - np.dot(y, np.roll(x, -1)))

    def smooth_closed(P, sigma):
        r = int(3 * sigma) + 1
        w = np.exp(-0.5 * (np.arange(-r, r + 1) / sigma) ** 2); w /= w.sum()
        n = len(P)
        reps = r // n + 1
        Q = np.concatenate([P] * (2 * reps + 1))
        out = np.stack([np.convolve(Q[:, i], w, 'same') for i in (0, 1)], 1)
        return out[reps * n:(reps + 1) * n]

    def resample(P, step=1.0):
        Q = np.vstack([P, P[:1]])
        seg = np.hypot(*np.diff(Q, axis=0).T)
        s = np.concatenate([[0], np.cumsum(seg)])
        n = max(8, int(s[-1] / step))
        t = np.linspace(0, s[-1], n, endpoint=False)
        return np.stack([np.interp(t, s, Q[:, i]) for i in (0, 1)], 1)

    def fit_line(P):
        c = P.mean(axis=0)
        u, sv, vt = np.linalg.svd(P - c)
        return c, vt[0]                                   # 通る点・向き

    def smooth_open(P, sigma):
        r = int(3 * sigma) + 1
        if len(P) < 5: return P
        r = min(r, len(P) - 1)
        head = 2 * P[0] - P[r:0:-1]
        tail = 2 * P[-1] - P[-2:-r - 2:-1]
        Q = np.vstack([head, P, tail])
        w = np.exp(-0.5 * (np.arange(-r, r + 1) / sigma) ** 2); w /= w.sum()
        out = np.stack([np.convolve(Q[:, i], w, 'same') for i in (0, 1)], 1)[r:r + len(P)]
        out[0], out[-1] = P[0], P[-1]
        return out

    K, CORNER, STRAIGHT = 9, math.radians(27), 3.2        # 角を見る幅・角とみなす曲がり・直線とみなすずれ (2 倍の画素)
    paths, stats = [], [0, 0, 0]
    for L in loops:
        if area(L) < min_area: continue                        # ごみと小さな穴は捨てる
        P = resample(smooth_closed(L, 1.6))
        n = len(P)
        if n < 4 * K:
            paths.append(smooth_closed(P, 2.0)); continue
        a1 = P - np.roll(P, K, axis=0); a2 = np.roll(P, -K, axis=0) - P
        ang = np.abs(np.arctan2(a1[:, 0] * a2[:, 1] - a1[:, 1] * a2[:, 0], (a1 * a2).sum(axis=1)))
        corners = [i for i in range(n) if ang[i] > CORNER and ang[i] == max(ang[(i + j) % n] for j in range(-K, K + 1))]
        corners = [c for i, c in enumerate(corners) if i == 0 or c - corners[i - 1] > 2]
        if len(corners) < 2:
            paths.append(smooth_closed(P, 5.0)); stats[2] += 1; continue
        secs = []
        for i, c0 in enumerate(corners):
            c1 = corners[(i + 1) % len(corners)]
            idx = [(c0 + j) % n for j in range(((c1 - c0) % n or n) + 1)]
            Q = P[idx]
            mrg = min(7, max(1, len(Q) // 4))
            core = Q[mrg:len(Q) - mrg] if len(Q) > 2 * mrg + 2 else Q
            c, dv = fit_line(core)
            dev = np.abs((core - c) @ np.array([-dv[1], dv[0]])).max()
            if dev < max(STRAIGHT, 0.006 * len(Q)) or len(Q) < 14:
                angd = math.degrees(math.atan2(dv[1], dv[0])) % 180
                if min(angd, 180 - angd) < 2.2: dv = np.array([1.0, 0.0])        # ほぼ水平 → 水平
                elif abs(angd - 90) < 2.2: dv = np.array([0.0, 1.0])              # ほぼ垂直 → 垂直
                secs.append(('line', c, dv, Q)); stats[0] += 1
            else:
                secs.append(('curve', None, None, smooth_open(Q, 7.0))); stats[1] += 1
        out = []
        for i, sec in enumerate(secs):
            prv = secs[i - 1]
            corner = sec[3][0]
            if sec[0] == 'line' and prv[0] == 'line':
                (c1, d1), (c2, d2) = (prv[1], prv[2]), (sec[1], sec[2])
                den = d1[0] * d2[1] - d1[1] * d2[0]
                if abs(den) > 0.15:
                    t = ((c2[0] - c1[0]) * d2[1] - (c2[1] - c1[1]) * d2[0]) / den
                    X = c1 + d1 * t
                    if np.hypot(*(X - corner)) < 14: corner = X
            elif sec[0] == 'line' or prv[0] == 'line':
                c, dv = (sec[1], sec[2]) if sec[0] == 'line' else (prv[1], prv[2])
                corner = c + dv * ((corner - c) @ dv)
            out.append(corner)
            if sec[0] == 'curve':
                Q = sec[3][1:-1]
                out.extend(Q[::2])
        paths.append(np.array(out))
    print('輪:', len(paths), ' 直線:', stats[0], ' 曲線:', stats[1], ' 角の無い輪:', stats[2])
    return paths

paths = trace(white)
def place(ps):                          # バイクの線をロゴの中の位置へ (縮めて動かす)
    off = np.array([BIKE_CX * S - bm.width * BIKE_K / 2, BIKE_CY * S - bm.height * BIKE_K / 2])
    return [P * BIKE_K + off for P in ps]
bike_paths = place(trace(bm, 900))           # バイクの白い所
sil_paths = place(trace(sm, 900))            # バイクの全体の形 (黒い所の下地と輪郭に使う)

# --- 3.5 描き直す形 (横の長い線・斜めの帯) ---
def poly(pts): paths.append(np.array(pts, float) * S)
bar_paths = [np.array([(28, 393), (130, 390.4), (2040, 390.4), (2142, 393), (2040, 395.6), (130, 395.6)], float) * S]   # 横の長い線: 別の層にして、文字・星・輪の線より手前に描く (重なった所で線がまざらない)
SH = 0.875                                                                                  # 帯の傾き (下へ 1 進むと左へ 0.875)
for right, top in ((184, 410), (887, 410), (2030, 410)):                                    # 一番太い帯の右上の角
    x, hgt = right, 26
    for wdt in (34, 16, 10, 6):
        poly([(x - wdt, top), (x, top), (x - SH * hgt, top + hgt), (x - wdt - SH * hgt, top + hgt)])
        x -= wdt + 9

# --- 4. SVG ---
def dpath(paths): return ' '.join('M' + ' L'.join(f'{x / S:.2f},{y / S:.2f}' for x, y in P) + ' Z' for P in paths)
dstr_old = ' '.join('M' + ' L'.join(f'{x / S:.2f},{y / S:.2f}' for x, y in P) + ' Z' for P in paths)
NO_BIKE = 'nobike' in sys.argv[4:]          # 4 つ目に nobike と書くと、バイクを入れないロゴになる
bike_svg = '' if NO_BIKE else f'''<path d="{dpath(sil_paths)}" fill="#06080d" stroke="url(#metal)" stroke-width="3.2" stroke-linejoin="round" paint-order="stroke fill"/>
<path d="{dpath(bike_paths)}" fill="url(#metal)" fill-rule="evenodd" stroke="#06080d" stroke-width="5.5" stroke-linejoin="round" paint-order="stroke fill"/>
'''
if 'silhouette' in sys.argv[4:]:           # 4 つ目に silhouette と書くと、バイクは真横から見た簡単な形になる (車体と車輪 2 つを合わせた 1 つのシルエット。中の線は無し。文字と同じ塗りと輪郭)
    # 立体 (bike3d.html) の横から見た形を、大きな特徴だけ残して点で書いたもの (単位は立体と同じ。前が -x・上が +y): 風よけ・羽・タンク・とがる尾・後輪の腕・腹・前の板
    BODY = [(-129, 62), (-60, 96), (-18, 131), (-16, 99), (34, 100), (-10, 64), (41, 71), (53, 54), (140, 52), (174, 62), (261, 79), (165, 36), (125, 14),
            (228, 12), (228, -10), (112, -9), (106, -36), (-18, -30), (-24, -12), (-125, -12)]
    FWX, RWX, WR, SK = -150, 228, 50, 0.6                   # 車輪の軸の x・半径・縮める倍率 (前輪の前から後輪の後ろまでで約 290)
    top = lambda x: sw_bot(x) - sw_thk(x)                   # 下の輪の線の上のふち
    fx = BIKE_CX - 120; rx = fx                              # 前輪が線に乗る所。後輪は、軸の間の長さが合う所を探す (線が傾いているので少しずつ寄せる)
    for _ in range(30): rx = fx + np.sqrt(max(0.0, ((RWX - FWX) * SK) ** 2 - (top(rx) - top(fx)) ** 2))
    ang = np.arctan2(top(rx) - top(fx), rx - fx)            # 2 つの車輪が線に乗る傾き
    ca, sa = np.cos(ang), np.sin(ang)
    def put(x, y):                                           # 立体の点 → ロゴの点 (前輪の接地点を軸に回す。線の太さの半分だけ沈める)
        u, v = (x - FWX) * SK, -(y + WR) * SK + 2.75
        return fx + u * ca - v * sa, top(fx) + u * sa + v * ca
    # 車体と車輪を 1 つのシルエットにする: 先に全部の形を黒いふち付きで描き、その上に全部の形を塗りだけで重ねる (形どうしの境の線が塗りで隠れ、外の輪郭だけ残る)
    shapes = ['<path d="M' + ' L'.join('%.2f,%.2f' % put(x, y) for x, y in BODY) + ' Z" %s/>'] + ['<circle cx="%.2f" cy="%.2f" r="%.2f" %%s/>' % (*put(wx, 0), WR * SK) for wx in (FWX, RWX)]
    bike_svg = ''.join(sh % st + '\n' for st in ('fill="#06080d" stroke="#06080d" stroke-width="5.5" stroke-linejoin="round"', 'fill="url(#metal)"') for sh in shapes)
svg = f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}">
<defs>
<linearGradient id="metal" gradientUnits="userSpaceOnUse" x1="0" y1="0" x2="0" y2="{H}">
<stop offset="0" stop-color="#ffffff"/><stop offset="{196 / H:.4f}" stop-color="#ffffff"/><stop offset="{300 / H:.4f}" stop-color="#eef2f8"/>
<stop offset="{378 / H:.4f}" stop-color="#bcc8d9"/><stop offset="{388 / H:.4f}" stop-color="#ffffff"/><stop offset="{440 / H:.4f}" stop-color="#ffffff"/>
<stop offset="{520 / H:.4f}" stop-color="#eef2f8"/><stop offset="{575 / H:.4f}" stop-color="#cfd8e6"/><stop offset="1" stop-color="#b6c2d4"/>
</linearGradient>
</defs>
<path d="{dpath(paths)}" fill="url(#metal)" fill-rule="evenodd" stroke="#06080d" stroke-width="5.5" stroke-linejoin="round" paint-order="stroke fill"/>
<path d="{dpath(bar_paths)}" fill="url(#metal)" stroke="#06080d" stroke-width="5.5" stroke-linejoin="round" paint-order="stroke fill"/>
{bike_svg}</svg>'''
open(OUT, 'w').write(svg)
