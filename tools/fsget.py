#!/usr/bin/env python3
# fsget.py ОБРАЗ /путь ФАЙЛ — достать файл из RunixFS2 (дискета) на Mac
import struct, sys
SEC, FAT, FAT_N, DATA = 512, 701, 9, 712
CLUSTERS, END = 2880 - DATA, 0xFFFF
E = struct.Struct('<24sIHBB')
img = open(sys.argv[1], 'rb').read()
fat = struct.unpack('<%dH' % (FAT_N * 256), img[FAT * SEC:(FAT + FAT_N) * SEC])
def chain(c):
    while c != END and c < CLUSTERS:
        yield c; c = fat[c]
def data(c): return b''.join(img[(DATA + x) * SEC:(DATA + x + 1) * SEC] for x in chain(c))
cur = 0
parts = [p for p in sys.argv[2].split('/') if p]
for k, part in enumerate(parts):
    d = data(cur)
    for i in range(0, len(d), 32):
        name, size, first, typ, _ = E.unpack(d[i:i + 32])
        if typ and name.split(b'\0')[0].decode('utf-8', 'replace') == part:
            if k == len(parts) - 1: open(sys.argv[3], 'wb').write(data(first)[:size]); sys.exit(0)
            cur = first; break
    else: sys.exit('not found: ' + part)
