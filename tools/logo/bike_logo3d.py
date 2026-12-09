# ロゴの左下の乗り物を、立体から描いたバイクのシルエット (斜め上から) に描き替える。
#   python3 bike_logo3d.py 元.png 出力.png 描いた絵の頭 (b3 → b3_normal.png / b3_id.png) 中心x 中心y 幅(px) 傾き(度)
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageChops

SRC, OUT, PASS = sys.argv[1:4]
CX, CY, WIDTH, ANGLE = (float(v) for v in sys.argv[4:8])

# --- 1. 立体の絵から 白い形・黒い線 を拾う ---
nrm = np.array(Image.open(PASS + '_normal.png').convert('RGBA')).astype(int)
ids = np.array(Image.open(PASS + '_id.png').convert('RGBA')).astype(int)
mask = ids[..., 3] > 0
def edges(img, thr):
    e = np.zeros(img.shape[:2], bool)
    for ax in (0, 1):
        d = np.abs(np.diff(img[..., :3], axis=ax)).max(axis=2) > thr
        if ax == 0: e[:-1] |= d; e[1:] |= d
        else: e[:, :-1] |= d; e[:, 1:] |= d
    return e
line = (edges(nrm, 26) | edges(ids, 8)) & mask
fill_black = mask & (ids[..., 0] > 200) & (ids[..., 1] < 60) & (ids[..., 2] < 60)
L = lambda b: Image.fromarray((b * 255).astype(np.uint8))
ys, xs = np.nonzero(mask)
box = (xs.min() - 40, ys.min() - 40, xs.max() + 40, ys.max() + 40)
k = WIDTH / (xs.max() - xs.min())                       # 縮める割合
grow = lambda m, px: m.filter(ImageFilter.MaxFilter(2 * max(1, int(round(px / k))) + 1))
white = L(mask).crop(box)
black = ImageChops.lighter(grow(L(line).crop(box), 0.9), L(fill_black).crop(box))
black = ImageChops.multiply(black, white)
edge = grow(white, 3.0)
def fit(m):
    m = m.resize((int(m.width * k), int(m.height * k)), Image.LANCZOS)
    return m.rotate(-ANGLE, resample=Image.BICUBIC, expand=True)
white, black, edge = fit(white), fit(black), fit(edge)

im = Image.open(SRC).convert('RGBA')
W, H = im.size
# --- 2. 元の乗り物を消す (手でなぞった形。切り抜きの座標 /2 + (40, 380)) ---
car = [(608,505),(636,452),(698,396),(788,330),(868,294),(940,278),(990,286),(1004,304),(1078,286),(1128,304),
       (1064,350),(1014,404),(994,454),(942,484),(890,476),(820,506),(762,534),(712,548),(660,560),(622,556),(606,532)]
erase = Image.new('L', (W, H), 0)
ImageDraw.Draw(erase).polygon([(x / 2 + 40, y / 2 + 380) for x, y in car], fill=255)
erase = erase.filter(ImageFilter.MaxFilter(5))
ImageDraw.Draw(erase).polygon([(x / 2 + 40, y / 2 + 380) for x, y in [(745,503),(905,476),(905,508),(765,538)]], fill=255)
a = np.array(im)
a[np.array(erase) > 0] = 0
im = Image.fromarray(a)
# --- 3. 塗り (文字と同じ、白い細かいざらつき) ---
rng = np.random.default_rng(7)
noise = Image.fromarray((rng.random((H, W)) * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(1.6))
n = (np.array(noise).astype(float) - 127.5) / 127.5 * 4.0
v = np.clip(238 + n * 22, 196, 255)
tex = Image.fromarray(np.dstack([v - 6, v - 2, v, np.full_like(v, 255)]).clip(0, 255).astype(np.uint8))
# --- 4. 載せる ---
ox, oy = int(round(CX - white.width / 2)), int(round(CY - white.height / 2))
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
