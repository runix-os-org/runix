#!/usr/bin/env python3
"""mkfat.py — маленький FAT12 (4 МБ) для загрузки через UEFI:
   mkfat.py out.img EFI/BOOT/BOOTX64.EFI=build/BOOTX64.EFI RUNIX.IMG=runix-clean.img"""
import sys, struct
out = sys.argv[1]
files = [a.split('=', 1) for a in sys.argv[2:]]
import os
SPC, TOTAL, ROOTN = int(os.environ.get('SPC', 4)), int(os.environ.get('SECTORS', 8192)), 224
FATS = ((TOTAL // SPC + 2) * 3 // 2 + 511) // 512
RES = 1
DATA = RES + 2 * FATS + ROOTN * 32 // 512
img = bytearray(TOTAL * 512)
bs = bytearray(512)
bs[0:3] = b'\xEB\x3C\x90'; bs[3:11] = b'RUNIX   '
struct.pack_into('<HBHBHHBHHHII', bs, 11, 512, SPC, RES, 2, ROOTN, TOTAL, 0xF8, FATS, 32, 2, 0, 0)
struct.pack_into('<BBBI11s8s', bs, 36, 0x80, 0, 0x29, 0x52554E58, b'RUNIX EFI  ', b'FAT12   ')
bs[510:512] = b'\x55\xAA'
img[0:512] = bs
fat = [0xFF8, 0xFFF]
next_cl = [2]
def alloc(nbytes):
    n = max(1, (nbytes + SPC * 512 - 1) // (SPC * 512))
    first = next_cl[0]
    for i in range(n):
        fat.append(first + i + 1 if i < n - 1 else 0xFFF)
    next_cl[0] += n
    return first
def csec(c): return DATA + (c - 2) * SPC
def name83(n):
    if '.' in n and n not in ('.', '..'): b, e = n.rsplit('.', 1)
    else: b, e = n, ''
    return (b.upper().ljust(8)[:8] + e.upper().ljust(3)[:3]).encode()
def entry(n, attr, cl, size): return name83(n) + bytes([attr]) + bytes(10) + struct.pack('<HHHI', 0, 0x21, cl, size)  # дата 1980-01-01
tree = {}
for path, src in files:
    parts = path.split('/'); d = tree
    for p in parts[:-1]: d = d.setdefault(p, {})
    d[parts[-1]] = open(src, 'rb').read()
def write_dir(d, parent_cl, self_cl):
    ents = []
    if self_cl: ents += [entry('.', 0x10, self_cl, 0), entry('..', 0x10, parent_cl, 0)]
    for name, v in d.items():
        if isinstance(v, dict):
            cl = alloc(512 * SPC); ents.append(entry(name, 0x10, cl, 0)); write_dir(v, self_cl, cl)
        else:
            cl = alloc(len(v)); ents.append(entry(name, 0x20, cl, len(v)))
            o = csec(cl) * 512; img[o:o + len(v)] = v
    raw = b''.join(ents)
    o = (RES + 2 * FATS) * 512 if not self_cl else csec(self_cl) * 512
    img[o:o + len(raw)] = raw
write_dir(tree, 0, 0)
fb = bytearray(FATS * 512)
for i, v in enumerate(fat):
    o = i * 3 // 2
    if i & 1: fb[o] = (fb[o] & 0x0F) | ((v << 4) & 0xF0); fb[o + 1] = v >> 4
    else: fb[o] = v & 0xFF; fb[o + 1] = (fb[o + 1] & 0xF0) | (v >> 8)
for k in range(2): img[(RES + k * FATS) * 512:(RES + (k + 1) * FATS) * 512] = fb
assert next_cl[0] < 4085 and csec(next_cl[0]) <= TOTAL, 'не помещается'
open(out, 'wb').write(img)
print(out, 'clusters used', next_cl[0] - 2)
