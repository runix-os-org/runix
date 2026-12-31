# (4.7) Прошивки MediaTek Wi-Fi (mwx) группами: патч и основная вместе; сами файлы не меняются. Устройство файла — как у tools/mkiwx.py, распаковывает mwx/mwx.c
# mkmwx.py ПАПКА-С-ФАЙЛАМИ ВЫХОД ГРУППА [raw]
import sys, os, struct, lzma
G = {'mwx-7961': ['mt7961_patch_mcu_1a_2_hdr', 'mt7961_ram_code_1a', 'mt7961_patch_mcu_1_2_hdr', 'mt7961_ram_code_1'],
     'mwx-7922': ['mt7922_patch_mcu_1_1_hdr', 'mt7922_ram_code_1'], 'mwx-7925': ['mt7925_patch_mcu_1_1_hdr', 'mt7925_ram_code_1_1']}
src, out, g = sys.argv[1:4]
at = 8 + 32 * len(G[g]); head = b'IWXG' + struct.pack('<I', len(G[g])); data = b''
for n in G[g]:
    d = open(os.path.join(src, 'mwx-' + n), 'rb').read()
    head += n.replace('_hdr', '').encode().ljust(24, b'\0') + struct.pack('<II', at + len(data), len(d))
    data += d + bytes(-len(d) % 16)
d = head + data
if len(sys.argv) > 4: z = d; g += '.raw'
else: z = b'RXZ1' + struct.pack('<I', len(d)) + b'LZ' + lzma.compress(d, lzma.FORMAT_RAW, filters=[{'id': lzma.FILTER_LZMA1, 'dict_size': 1 << 23, 'lc': 3, 'lp': 0, 'pb': 0, 'nice_len': 273, 'mf': lzma.MF_BT4, 'depth': 200, 'mode': lzma.MODE_NORMAL}])
open(os.path.join(out, g), 'wb').write(z); print(g, len(d), len(z), hex(len(z)))
