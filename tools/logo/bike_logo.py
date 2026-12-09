# ロゴの左下の乗り物を、バイクのシルエットに描き替える。
import sys, math
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageChops

SRC, OUT = sys.argv[1], sys.argv[2]
CX, CY = float(sys.argv[3]), float(sys.argv[4])      # バイクの中心 (元の絵の座標)
SCALE, ANGLE = float(sys.argv[5]), float(sys.argv[6])  # 大きさ・傾き (度。正で前が下がる)
SS = 4

im = Image.open(SRC).convert('RGBA')
W, H = im.size

# --- 1. 元の乗り物を消す (手でなぞった形。切り抜きの座標 /2 + (40, 380)) ---
car = [(608,505),(636,452),(698,396),(788,330),(868,294),(940,278),(990,286),(1004,304),(1078,286),(1128,304),
       (1064,350),(1014,404),(994,454),(942,484),(890,476),(820,506),(762,534),(712,548),(660,560),(622,556),(606,532)]
car = [(x / 2 + 40, y / 2 + 380) for x, y in car]
erase = Image.new('L', (W, H), 0)
ImageDraw.Draw(erase).polygon(car, fill=255)
erase = erase.filter(ImageFilter.MaxFilter(5))
ImageDraw.Draw(erase).polygon([(x / 2 + 40, y / 2 + 380) for x, y in [(745,503),(905,476),(905,508),(765,538)]], fill=255)
a = np.array(im)
a[np.array(erase) > 0] = 0
im = Image.fromarray(a)

# --- 2. 塗りの模様 (文字の白い所から取る) ---
src = np.array(Image.open(SRC).convert('RGBA'))
P = 40
patch = None
for y in range(200, 380, 6):
    for x in range(250, 1700, 6):
        w = src[y:y + P, x:x + P]
        if w[..., 3].min() == 255 and w[..., :3].min() > 150:
            patch = w
            break
    if patch is not None:
        break
if patch is None:
    patch = np.full((P, P, 4), 235, np.uint8); patch[..., 3] = 255
tile = np.concatenate([np.concatenate([patch, patch[:, ::-1]], 1), np.concatenate([patch[::-1], patch[::-1, ::-1]], 1)], 0)
rng = np.random.default_rng(7)
noise = Image.fromarray((rng.random((H, W)) * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(1.6))
n = (np.array(noise).astype(float) - 127.5) / 127.5 * 4.0          # 文字と同じ、細かいざらつき
v = np.clip(238 + n * 22, 196, 255)
tex = Image.fromarray(np.dstack([v - 6, v - 2, v, np.full_like(v, 255)]).clip(0, 255).astype(np.uint8))

# --- 3. バイクの形 (横から。前が左・y は上。車輪の中心が y = 0) ---
C = 420  # 作業用のキャンバスの半分
k = SCALE * SS
def pt(p):
    return (C * SS / 1 * 0 + (C + p[0] * SCALE) * SS, (C - p[1] * SCALE) * SS)
def poly(d, pts, fill):
    d.polygon([pt(p) for p in pts], fill=fill)
def disc(d, c, r, fill):
    x, y = pt(c); r *= k
    d.ellipse([x - r, y - r, x + r, y + r], fill=fill)
def bar(d, a, b, w, fill):
    d.line([pt(a), pt(b)], fill=fill, width=int(w * k))
    disc(d, a, w / 2, fill); disc(d, b, w / 2, fill)

R = 54
FW, RW = (-140, 0), (140, 0)
cowl = [(-224, 12), (-208, 40), (-72, 126), (-30, 168), (-48, 126), (2, 150), (-14, 92), (-2, 52), (-60, 22), (-150, 4)]
body = [(-66, -14), (-34, 92), (22, 96), (58, 70), (100, 62), (124, 34), (96, -18), (0, -26)]
tail = [(66, 60), (92, 108), (150, 124), (206, 112), (222, 92), (186, 74), (150, 58), (120, 48)]
fin = [(138, 72), (322, 52), (146, 44)]
size = 2 * C * SS
white = Image.new('L', (size, size), 0)
d = ImageDraw.Draw(white)
for c in (FW, RW):
    disc(d, c, R, 255)
for p in (cowl, body, tail, fin):
    poly(d, p, 255)
bar(d, (-14, 6), FW, 26, 255)
bar(d, (26, 2), RW, 26, 255)

black = Image.new('L', (size, size), 0)
d = ImageDraw.Draw(black)
for c in (FW, RW):          # タイヤと円盤の境の輪
    disc(d, c, 43, 255); disc(d, c, 36, 0)
# 輪の上に白い腕を戻す (腕のふちは黒)
arms = Image.new('L', (size, size), 0)
da = ImageDraw.Draw(arms)
bar(da, (-14, 6), FW, 26, 255); bar(da, (26, 2), RW, 26, 255)
arm_edge = ImageChops.subtract(arms.filter(ImageFilter.MaxFilter(2 * int(1.6 * SS) + 1)), arms)
black = ImageChops.subtract(black, arms)
black = ImageChops.lighter(black, arm_edge)
d = ImageDraw.Draw(black)
lw = int(3.2 * SS)
def line(pts, w=lw):
    d.line([pt(p) for p in pts], fill=255, width=w, joint='curve')
for c in (FW, RW):          # 軸のボルト
    disc(d, c, 7, 255)
line([(-224, 12), (-150, 4), (-60, 22), (-2, 52), (-14, 92), (2, 150)])      # カウルの下と後ろのふち
line([(-208, 40), (-60, 100), (-48, 126)], int(2.4 * SS))                       # カウルの折れ目
line([(66, 60), (120, 48), (150, 58)])                                          # 座る所と後ろの境
line([(92, 108), (120, 80), (186, 74)], int(2.4 * SS))                          # 後ろの箱の折れ目
poly(d, [(-18, 66), (10, 70), (30, 44), (2, 40)], 255)                          # 骨組みの穴
poly(d, [(40, 40), (70, 44), (84, 22), (54, 18)], 255)
poly(d, [(-30, 28), (-8, 30), (0, 6), (-24, 2)], 255)
black = ImageChops.multiply(black, white)

rot = lambda m: m.rotate(-ANGLE, resample=Image.BICUBIC, center=(C * SS, C * SS))
white, black = rot(white), rot(black)
edge = white.filter(ImageFilter.MaxFilter(2 * int(3.0 * SS) + 1))               # 外の黒いふち
down = lambda m: m.resize((2 * C, 2 * C), Image.LANCZOS)
white, black, edge = down(white), down(black), down(edge)

ox, oy = int(round(CX - C)), int(round(CY - C))
def place(m):
    full = Image.new('L', (W, H), 0)
    full.paste(m, (ox, oy))
    return full
white, black, edge = place(white), place(black), place(edge)
dark = Image.new('RGBA', (W, H), (6, 8, 14, 255))
im = Image.composite(dark, im, edge)
im = Image.composite(tex, im, white)
im = Image.composite(dark, im, black)
im.save(OUT)
c = im.crop((40, 380, 900, 724))
bg = Image.new('RGBA', c.size, (40, 60, 110, 255)); bg.alpha_composite(c)
bg.resize((c.width * 2, c.height * 2), Image.LANCZOS).save(OUT.replace('.png', '_crop.png'))
bg2 = Image.new('RGBA', im.size, (0, 0, 0, 255)); bg2.alpha_composite(im); bg2.save(OUT.replace('.png', '_black.png'))
