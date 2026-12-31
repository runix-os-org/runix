#!/usr/bin/env python3
"""(4.5) Программа Runix -> файл .rux (как .exe у Windows).
   mkrux.py ВХОД.bin ВЫХОД.rux [--name Имя] [--version 1.0] [--author Автор] [--icon значок.png]
   Без --icon значок рисуется сам: цветной квадрат с первой буквой имени.
   mkrux.py --many ПАПКА prog/a.c prog64/b.c ...   — все сразу: ПАПКА/a.bin -> ПАПКА/a.rux

Устройство .rux (числа — младшим байтом вперёд), заголовок 84 байта (со своим значком — 260):
   0  "RUX1"           4  u16 размер заголовка (84 или 260)   6  u8 флаги: 1 окно, 2 64 бит, 4 сжато (deflate), 8 нужен интернет (--net или @@RUNIX-INTERNET@@)
   7  u8 значок: 0 нет, 1 свой 16x16 (в заголовке), 2 рисует система: цветной квадрат и первая буква имени
   8  u32 размер данных в файле   12 u32 размер после распаковки   16 u32 отпечаток данных (FNV-1a)
  20  имя (24, UTF-8)  44 версия (12)  56 автор (24)  80 u8 u8 — нужна Runix не старше (4, 5)  82 два нуля
  84  палитра значка: 16 цветов RGB (48)   132 точки значка 16x16 по 4 бита (128) — только если значок свой
 84/260  сама программа (RUNX или RUN6), как её делает objcopy"""
import sys, struct, zlib, os, argparse, re
import rzip
def main(argv):
  a = argparse.ArgumentParser()
  a.add_argument('src'); a.add_argument('dst')
  a.add_argument('--name'); a.add_argument('--version'); a.add_argument('--author', default='Runix'); a.add_argument('--icon'); a.add_argument('--net', action='store_true')
  o = a.parse_args(argv)
  d = open(o.src, 'rb').read()
  if d[:4] not in (b'RUNX', b'RUN6'): sys.exit('mkrux: %s — не программа Runix (нужна подпись RUNX или RUN6)' % o.src)
  here = os.path.dirname(os.path.abspath(__file__))
  ver = o.version or re.search(r'#define RUNIX_BASE +"([^"]+)"', open(os.path.join(here, '..', 'runix.h'), encoding='utf-8').read())[1]
  name = o.name or os.path.basename(o.src).split('.')[0]
  flags = (1 if b'@@RUNIX-WINDOW-APP@@' in d else 0) | (2 if d[:4] == b'RUN6' else 0) | (8 if o.net or b'@@RUNIX-INTERNET@@' in d else 0)
  z = rzip.compress(d)[2:-4]
  if len(z) < len(d): flags |= 4
  else: z = d
  h = 2166136261
  for b in z: h = ((h ^ b) * 16777619) & 0xFFFFFFFF

  def icon():
      from PIL import Image, ImageDraw, ImageFont
      if o.icon:
          im = Image.open(o.icon).convert('RGBA').resize((16, 16))
      else:
          im = Image.new('RGBA', (16, 16), (0, 0, 0, 0)); dr = ImageDraw.Draw(im)
          hue = sum(name.encode()) * 47 % 360
          import colorsys
          r, g, b = [int(x * 255) for x in colorsys.hsv_to_rgb(hue / 360, 0.65, 0.85)]
          dr.rounded_rectangle((0, 0, 15, 15), 4, fill=(r, g, b, 255))
          f = ImageFont.truetype(os.path.join(here, '..', 'fonts', 'DejaVuSans-Bold.ttf'), 12)
          ch = name[0].upper()
          w = dr.textlength(ch, font=f)
          dr.text(((16 - w) / 2, 0), ch, font=f, fill=(255, 255, 255, 255))
      rgb = Image.new('RGB', (16, 16)); rgb.paste(im.convert('RGB'))
      q = rgb.quantize(15)
      pal = q.getpalette()[:45]
      pal = [0, 0, 0] + pal + [0] * (45 - len(pal))          # 0 — прозрачный
      px = [0 if im.getpixel((x, y))[3] < 128 else q.getpixel((x, y)) + 1 for y in range(16) for x in range(16)]
      return bytes(pal[:48]), bytes((px[i] << 4) | px[i + 1] for i in range(0, 256, 2))
  if o.icon: pal, pix, has = *icon(), 1
  else: pal, pix, has = b'', b'', 2
  t = lambda s, n: s.encode('utf-8')[:n - 1].ljust(n, b'\0')
  need = [int(re.match(r'\d+', x)[0]) for x in ver.split('.')[:2]] + [0, 0]
  hd = b'RUX1' + struct.pack('<HBBIII', 260 if has == 1 else 84, flags, has, len(z), len(d), h) + t(name, 24) + t(ver, 12) + t(o.author, 24) + bytes([need[0], need[1], 0, 0]) + pal + pix
  assert len(hd) in (84, 260)
  open(o.dst, 'wb').write(hd + z)

if sys.argv[1:2] == ['--many']:
    d = sys.argv[2]
    for c in sys.argv[3:]:
        n = os.path.basename(c)[:-2]
        ic = os.path.join(os.path.dirname(c), 'icons', n + '.png')      # свой значок: prog/icons/ИМЯ.png
        if not os.path.exists(ic): ic = os.path.join(os.path.dirname(c), '..', 'prog', 'icons', n + '.png')
        main(['%s/%s.bin' % (d, n), '%s/%s.rux' % (d, n)] + (['--icon', ic] if os.path.exists(ic) else []))
else:
    main(sys.argv[1:])
