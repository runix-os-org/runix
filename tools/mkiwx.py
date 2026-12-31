# (4.7) Прошивки Intel Wi-Fi 6 (iwx) группами: похожие файлы вместе сжимаются в 4 раза лучше. Сами файлы не меняются.
# mkiwx.py ПАПКА-С-ФАЙЛАМИ ВЫХОД ГРУППА. Внутри: "IWXG", число, записи {имя 24, начало, длина}, файлы. Распаковывает iwx/iwx.c (loadfirmware)
import sys, os, struct, lzma
G = {'iwx-hr': ['Qu-b0-hr-b0-77', 'Qu-c0-hr-b0-77', 'QuZ-a0-hr-b0-77', 'cc-a0-77'],
     'iwx-jf': ['Qu-b0-jf-b0-77', 'Qu-c0-jf-b0-77', 'QuZ-a0-jf-b0-77', 'so-a0-jf-b0-77'],
     'iwx-gf': ['ty-a0-gf-a0-77', 'ty-a0-gf-a0.pnvm', 'so-a0-gf-a0-77', 'so-a0-gf-a0.pnvm'],
     'iwx-gf4': ['so-a0-gf4-a0-77', 'so-a0-gf4-a0.pnvm', 'so-a0-hr-b0-77'],
     'iwx-ma': ['ma-b0-hr-b0-89', 'ma-b0-gf-a0-89', 'ma-b0-gf-a0.pnvm', 'ma-b0-gf4-a0-89', 'ma-b0-gf4-a0.pnvm']}
src, out, g = sys.argv[1:4]
at = 8 + 32 * len(G[g]); head = b'IWXG' + struct.pack('<I', len(G[g])); data = b''
for n in G[g]:
    d = open(os.path.join(src, 'iwx-' + n), 'rb').read()
    head += ('iwx-' + n).encode().ljust(24, b'\0') + struct.pack('<II', at + len(data), len(d))
    data += d + bytes(-len(d) % 16)
d = head + data
f = [{'id': lzma.FILTER_LZMA1, 'dict_size': 1 << 23, 'lc': 3, 'lp': 0, 'pb': 2, 'nice_len': 273, 'mf': lzma.MF_BT4, 'depth': 200, 'mode': lzma.MODE_NORMAL}]
f[0]['pb'] = 0                                      # так ждёт распаковщик ядра (lzma.c)
z = b'RXZ1' + struct.pack('<I', len(d)) + b'LZ' + lzma.compress(d, lzma.FORMAT_RAW, filters=f)
open(os.path.join(out, g), 'wb').write(z)
print(g, len(d), len(z), hex(len(z)))
