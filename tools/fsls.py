#!/usr/bin/env python3
# fsls.py — список файлов RunixFS2 на образе дискеты с размерами (что занимает место)
import struct, sys
SEC, FAT, FAT_N, DATA = 512, 701, 9, 712
CLUSTERS, END = 2880 - DATA, 0xFFFF
E = struct.Struct('<24sIHBB')
img = open(sys.argv[1], 'rb').read()
fat = struct.unpack('<%dH' % (FAT_N * 256), img[FAT * SEC:(FAT + FAT_N) * SEC])
def chain(c):
    while c != END and c < CLUSTERS:
        yield c; c = fat[c]
def walk(c, path, out):
    data = b''.join(img[(DATA + x) * SEC:(DATA + x + 1) * SEC] for x in chain(c))
    for i in range(0, len(data), 32):
        name, size, first, typ, _ = E.unpack(data[i:i + 32])
        name = name.split(b'\0')[0].decode('utf-8', 'replace')
        if not name or typ == 0: continue
        if typ == 2: walk(first, path + name + '/', out)
        else: out.append((size, path + name))
out = []
walk(0, '/', out)
used = sum(1 for c in range(1, CLUSTERS) if fat[c])
print('used %d KB, free %d KB of %d KB' % (used // 2, (CLUSTERS - 1 - used) // 2, CLUSTERS // 2))
for s, p in sorted(out, reverse=True)[:int(sys.argv[2]) if len(sys.argv) > 2 else 25]: print('%8d  %s' % (s, p))
