# ロゴの文字 STTELA を STELLA に直す: 2 つ目の T を消し、E を左へ、L をもう 1 つ置く。
#   python3 fix_spelling.py 元.png 出力.png
import sys
import numpy as np
from PIL import Image, ImageDraw

SRC, OUT = sys.argv[1:3]
im = Image.open(SRC).convert('RGBA')
W, H = im.size
Z = lambda pts: [(x / 2 + 700, y / 2 + 150) for x, y in pts]     # 2 倍に拡大した切り抜きの座標 → 元の座標

def cut(poly):
    m = Image.new('L', (W, H), 0)
    ImageDraw.Draw(m).polygon(Z(poly), fill=255)
    g = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    g.paste(im, (0, 0), m)
    return g

E = cut([(744, 120), (1090, 120), (1090, 126), (1240, 126), (1240, 462), (668, 462), (668, 196)])
L = cut([(1252, 114), (1772, 114), (1772, 384), (1712, 462), (1252, 462)])

# 2 つ目の T と E を消す (1 つ目の T の右はしと、下の横線は残す)
a = np.array(im)
m = Image.new('L', (W, H), 0)
ImageDraw.Draw(m).polygon(Z([(160, 112), (1240, 112), (1240, 462), (92, 462), (92, 214)]), fill=255)
a[np.array(m) > 0] = 0
im = Image.fromarray(a)

# 輪の細い線: E の右上で終わっていたので、同じ傾きで左下へ伸ばす (新しい L の縦棒の後ろに隠れる)
# (元の線を測った式: y = -0.3697 x + 678.97。白 3 px・まわりに暗いふち)
from PIL import ImageFilter
f = lambda x: -0.3697 * x + 678.97
seg = [(1298, f(1298)), (1100, f(1100))]
halo = Image.new('L', (W, H), 0)
ImageDraw.Draw(halo).line(seg, fill=255, width=9)
halo = halo.filter(ImageFilter.GaussianBlur(1.2))
im.paste(Image.new('RGBA', (W, H), (8, 10, 16, 255)), (0, 0), halo)
core = Image.new('L', (W * 4, H * 4), 0)
ImageDraw.Draw(core).line([(x * 4, y * 4) for x, y in seg], fill=255, width=11)
im.paste(Image.new('RGBA', (W, H), (240, 245, 252, 255)), (0, 0), core.resize((W, H), Image.LANCZOS))

shift = lambda g, dx: g.transform((W, H), Image.AFFINE, (1, 0, -dx, 0, 1, 0))
im.alpha_composite(shift(E, -280))      # E を 2 つ目の T の場所へ
im.alpha_composite(shift(L, -272))      # L をもう 1 つ、E のあった場所へ
im.save(OUT)
c = im.crop((150, 120, 2000, 440))
bg = Image.new('RGBA', c.size, (40, 60, 110, 255)); bg.alpha_composite(c); bg.save(OUT.replace('.png', '_word.png'))
