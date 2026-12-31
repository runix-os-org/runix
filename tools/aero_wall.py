#!/usr/bin/env python3
# aero_wall.py — свои обои «Frutiger» для Runix: всё нарисовано формулами, чужих картинок нет.
# python3 tools/aero_wall.py  ->  pictures/aero-big.webp, aero64.webp, aero32.webp
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFilter
W, H = 1600, 1000
R = np.random.default_rng(47)
Y, X = np.mgrid[0:H, 0:W].astype(np.float32)
def noise(sx, sy, octs, seed):                      # плавный шум: сумма размытых случайных сеток
    r = np.random.default_rng(seed); o = np.zeros((H, W), np.float32); a = 1; t = 0
    for k in range(octs):
        g = r.random((max(2, int(H / sy * 2 ** k)) + 2, max(2, int(W / sx * 2 ** k)) + 2)).astype(np.float32)
        o += a * np.asarray(Image.fromarray(g).resize((W, H), Image.BICUBIC)); t += a; a *= .52
    return o / t
def mix(a, b, m): return a + (np.asarray(b, np.float32) - a) * m[..., None]
def sm(a, b, x): t = np.clip((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t)
HZ = 600
c = np.zeros((H, W, 3), np.float32)
c = mix(c + np.float32([18, 92, 206]), [150, 222, 255], sm(0, HZ, Y))                 # небо
sx, sy = 330, 170; d = np.hypot(X - sx, Y - sy)                                        # солнце слева
c = mix(c, [255, 255, 250], np.clip(np.exp(-(d / 120) ** 1.1) * 1.25, 0, 1))
# облака: кучки шаров на ровном донышке, сверху белые, снизу голубые, край рваный от шума
n = noise(60, 45, 5, 5) - .5
for cx, cy, w, h in ((770, 175, 200, 92), (1290, 130, 170, 74), (1090, 345, 230, 70), (165, 425, 175, 66), (1490, 440, 120, 44), (630, 455, 130, 40), (560, 60, 90, 30)):
    f = np.full((H, W), -.3, np.float32); lit = np.zeros((H, W), np.float32)
    for k in range(26):
        t = R.uniform(-1, 1); r = h * (.30 + .42 * (1 - t * t)) * R.uniform(.7, 1.1); x = cx + t * w; y = cy - r * .55 - h * .5 * (1 - t * t) * R.uniform(0, 1)
        q = 1 - np.hypot(X - x, (Y - y) * 1.05) / r
        new = q > f; f = np.where(new, q, f); lit = np.where(new, .5 - (Y - y) / r * .5 - (X - x) / r * .18, lit)
    f = f + n * .55; f = np.where(Y > cy, f - ((Y - cy) / (h * .28)) ** 2 * .6, f)
    lit = np.asarray(Image.fromarray(np.clip(lit * 255, 0, 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(5))).astype(np.float32) / 255
    col = np.float32([176, 208, 240]) + (np.float32([255, 255, 255]) - np.float32([176, 208, 240])) * sm(.12, .62, lit + n * .35 + (cy - Y) / h * .3)[..., None]
    c = c + (col - c) * (sm(.02, .30, f) * .97)[..., None]
# город из стекла на горизонте
im = Image.fromarray(np.clip(c, 0, 255).astype(np.uint8)); dr = ImageDraw.Draw(im, 'RGBA')
for layer in range(3):
    x = 760 + layer * 25
    while x < 1330 - layer * 25:
        w = int(R.integers(26, 58)); mid = 1 - abs(x - 1040) / 340
        h = int((90 + 210 * max(mid, 0) ** 1.3) * R.uniform(.55, 1.05) * (1 - layer * .2)); y0 = HZ + 25 - h
        base = [(120, 190, 232), (70, 156, 216), (36, 120, 190)][layer]; round_top = R.random() < .45
        for i in range(w):                          # блик поперёк здания
            t = i / w; k = .72 + .6 * np.exp(-((t - .3) / .16) ** 2) + .12 * t; top = y0 + (int(w * .5 * (1 - (1 - (2 * t - 1) ** 2) ** .5)) if round_top else 0)
            dr.line([(x + i, top), (x + i, HZ + 60)], fill=tuple(min(255, int(q * k)) for q in base))
        for yy in range(y0 + w // 2 + 4, HZ + 30, 7): dr.line([(x + 2, yy), (x + w - 3, yy)], fill=(225, 246, 255, 70))
        if R.random() < .3: dr.line([(x + w // 2, y0 - 34), (x + w // 2, y0)], fill=(230, 246, 255, 255), width=2)
        x += w + int(R.integers(-4, 14))
# ветряки
for wx, wy, s in ((560, 575, 105), (655, 590, 78), (1440, 580, 95)):
    dr.polygon([(wx - 3, wy + 40), (wx + 3, wy + 40), (wx + 1, wy - s), (wx - 1, wy - s)], fill=(250, 253, 255, 255))
    for a in (20, 140, 260):
        q = np.radians(a + wx); ex, ey = wx + np.cos(q) * s * .55, wy - s + np.sin(q) * s * .55; nx, ny = -np.sin(q) * 3.5, np.cos(q) * 3.5
        dr.polygon([(wx, wy - s), (wx + (ex - wx) * .25 + nx, wy - s + (ey - wy + s) * .25 + ny), (ex, ey)], fill=(250, 253, 255, 255))
c = np.asarray(im).astype(np.float32)
c = mix(c, [214, 240, 255], np.exp(-((Y - HZ - 15) / 60) ** 2) * .55)                   # дымка
# холмы: дальний, вода, ближние
def hill(top, a, b, seed, tex):
    global c
    k = np.clip((Y - top) / (H - top), 0, 1); g = np.float32(a) + (np.float32(b) - np.float32(a)) * k[..., None]
    g *= (1 + (noise(9, 14 * tex, 2, seed) - .5) * .34 + (noise(300, 90, 3, seed + 1) - .5) * .5)[..., None]
    g += (np.exp(-((Y - top) / 14) ** 2) * 46)[..., None] * np.float32([1, 1, .5])
    c = c + (g - c) * np.clip(Y - top + .5, 0, 1)[..., None]
hill(HZ + 22 + 16 * np.sin(X / 190) + 10 * np.sin(X / 83 + 1), (150, 214, 90), (92, 180, 50), 21, 1)
wt = sm(-1.5, 1.5, 46 - np.abs(Y - 706 - 12 * np.sin(X / 260)))                         # озеро
c = c + ((np.float32([70, 170, 232]) + (np.float32([170, 228, 252]) * .5) * sm(.45, .8, noise(160, 9, 4, 33))[..., None]) - c) * wt[..., None]
hill(735 - 58 * np.sin(X / 300 + .4) + 14 * np.sin(X / 97), (126, 212, 52), (40, 140, 24), 41, 2)
hill(905 - 90 * np.cos((X - 250) / 420), (150, 226, 60), (30, 124, 18), 61, 3)
# пузыри: прозрачные, с ободком, бликами и радугой
def bubble(bx, by, r):
    global c
    q = np.hypot(X - bx, Y - by) / r; ins = sm(1 + 1.5 / r, 1 - 1.5 / r, q); an = np.arctan2(Y - by, X - bx)
    rim = ins * np.clip(q, 0, 1) ** 7
    col = np.stack([200 + 55 * np.sin(an * 1.5 + 1), 235 + 20 * np.sin(an * 2 + 3), 250 + 5 * np.sin(an)], -1).astype(np.float32)
    c = c + (col - c) * (rim * .8 + ins * .07)[..., None]
    for ox, oy, rx, ry, p in ((-.36, -.44, .30, .17, .9), (.42, .5, .2, .09, .5)):
        ux, uy = (X - bx) / r - ox, (Y - by) / r - oy; s2 = .707; a, b = (ux - uy) * s2, (ux + uy) * s2
        c = mix(c, [255, 255, 255], sm(1.1, .35, np.hypot(a / rx, b / ry)) * p * ins)
for b in ((1370, 640, 118), (1190, 800, 66), (1500, 820, 46), (420, 560, 58), (250, 700, 84), (960, 90, 40), (560, 300, 34), (1045, 700, 26), (90, 560, 30)): bubble(*b)
# искры света
for _ in range(46):
    x, y, r = R.uniform(0, W), R.uniform(560, 980), R.uniform(3, 10)
    c = mix(c, [246, 255, 214], np.clip(np.exp(-np.hypot(X - x, Y - y) / r) * .9, 0, 1))
# блик от солнца
for t, r, col in ((.45, 46, (150, 255, 190)), (.7, 26, (255, 240, 160)), (1.15, 70, (150, 220, 255))):
    x, y = sx + (900 - sx) * t, sy + (560 - sy) * t; c = mix(c, col, sm(r, r - 5, np.hypot(X - x, Y - y)) * .16)
im = Image.fromarray(np.clip(c, 0, 255).astype(np.uint8)).filter(ImageFilter.UnsharpMask(2, 60, 2))
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); os.makedirs('pictures', exist_ok=True)
for name, w, lim in (('aero-big', 1600, 120000), ('aero64', 800, 17000), ('aero32', 560, 6600)):
    a = im if w == W else im.resize((w, w * H // W), Image.LANCZOS)
    lo, hi = 0, 85
    while lo < hi:                                  # самое высокое качество, что влезает в размер
        q = (lo + hi + 1) // 2; a.save('pictures/%s.webp' % name, quality=q, method=6)
        if os.path.getsize('pictures/%s.webp' % name) <= lim: lo = q
        else: hi = q - 1
    a.save('pictures/%s.webp' % name, quality=lo, method=6); print(name, w, 'качество', lo, os.path.getsize('pictures/%s.webp' % name))
