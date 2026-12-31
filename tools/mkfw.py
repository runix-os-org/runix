# (4.7) Прошивки Wi-Fi одним куском для флешки (make_usb.sh, wlan.c wfw_read).
# mkfw.py pack ВЫХОД ИМЯ=ФАЙЛ ...  — сжать прошивки один раз (wifi-fw/*.rxz)
# mkfw.py area ВЫХОД СБОРКА ПАПКА [ИМЯ=ФАЙЛ.rxz ...] — всё из папки + модули этой сборки
import sys, os, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rxl import pack
if sys.argv[1] == 'pack':
    os.makedirs(sys.argv[2], exist_ok=True)
    for a in sys.argv[3:]:
        n, f = a.split('=', 1); d = open(f, 'rb').read()
        if not n.startswith('lic-'): d = b'RXZ1' + struct.pack('<I', len(d)) + b'LZ' + pack(d)
        open(os.path.join(sys.argv[2], n), 'wb').write(d); print(n, len(d))
else:
    out, build, src = sys.argv[2], int(sys.argv[3]), sys.argv[4]
    L = [(n, os.path.join(src, n), 0) for n in sorted(os.listdir(src)) if not n.startswith('.')] + [(*a.split('=', 1), build) for a in sys.argv[5:]]
    ent = b''; data = b''; at = 8
    for n, f, b in L:
        d = open(f, 'rb').read(); s = 0
        for c in d: s = (s * 31 + c) & 0xFFFFFFFF
        assert len(n) < 16 and len(d) <= (0x1FF000 if n.startswith(('iwx-', 'mwx-', 'bwfm-')) else 0x6F000)
        ent += n.encode().ljust(16, b'\0') + struct.pack('<IIII', at, len(d), s, b)
        d += bytes(-len(d) % 4096); data += d; at += len(d) // 512
    assert len(L) <= 126
    open(out, 'wb').write((b'RUNIX-FW'.ljust(32, b'\0') + ent).ljust(4096, b'\0') + data)
    print('    прошивки Wi-Fi: %d, %d КБ' % (len(L), at // 2))
