#!/usr/bin/env python3
# ============================================================
#  fsput.py — положить файл в RunixFS2 на образе диска (с Mac).
#
#  python3 tools/fsput.py runix32.img /bin/hello build/hello.bin
#
#  Устроено так же, как RunixFS2 в ядре (fs.c):
#    сектор 700 — подпись "RUNIXFS2", 701..709 — таблица FAT
#    (2 байта на кластер: следующий, 0 — свободен, 0xFFFF — конец),
#    кластер c = сектор 712 + c, корневая папка — кластер 0.
#    Запись папки — 32 байта: имя (24), размер (4), первый кластер (2),
#    тип (1: файл, 2: папка), запас (1).
# ============================================================
import struct
import sys

SEC, SUPER, FAT, FAT_N, DATA = 512, 700, 701, 9, 712
CLUSTERS, END = 2880 - DATA, 0xFFFF
ENTRY = struct.Struct('<24sIHBB')

img_path, target, source = sys.argv[1], sys.argv[2], sys.argv[3]
img = bytearray(open(img_path, 'rb').read())
data = open(source, 'rb').read() if source != '-' else b''   # "-" — удалить файл


def sector(n):
    return img[n * SEC:(n + 1) * SEC]


def put_sector(n, b):
    img[n * SEC:(n + 1) * SEC] = b.ljust(SEC, b'\0')[:SEC]


if sector(SUPER)[:8] != b'RUNIXFS2':        # RunixFS2 ещё нет — размечаем
    put_sector(SUPER, b'RUNIXFS2')           # байт 8 = 0: ядро перенесёт старые файлы
    for i in range(FAT_N):
        put_sector(FAT + i, b'')
    put_sector(DATA, b'')
    fat = [0] * (FAT_N * 256)
    fat[0] = END
else:
    fat = list(struct.unpack('<%dH' % (FAT_N * 256), img[FAT * SEC:(FAT + FAT_N) * SEC]))


def chain(c):
    while c != END and c < CLUSTERS:
        yield c
        c = fat[c]


def alloc():
    for c in range(1, CLUSTERS):
        if fat[c] == 0:
            fat[c] = END
            return c
    sys.exit('disk is full')


def free(c):
    for x in list(chain(c)):
        fat[x] = 0


def entries(first):
    """Все записи папки: (кластер, номер, имя, размер, первый, тип)"""
    out = []
    for c in chain(first):
        s = sector(DATA + c)
        for i in range(16):
            name, size, fc, typ, _ = ENTRY.unpack_from(s, i * 32)
            out.append((c, i, name.split(b'\0')[0].decode(), size, fc, typ))
    return out


def write_entry(c, i, name, size, first, typ):
    s = bytearray(sector(DATA + c))
    ENTRY.pack_into(s, i * 32, name.encode(), size, first, typ, 0)
    put_sector(DATA + c, bytes(s))


def add_entry(dir_first, name, size, first, typ):
    for c, i, n, *_rest in entries(dir_first):
        if _rest[2] == 0:                    # свободная запись
            write_entry(c, i, name, size, first, typ)
            return
    last = list(chain(dir_first))[-1]        # папка полна — растим
    c = alloc()
    fat[last] = c
    put_sector(DATA + c, b'')
    write_entry(c, 0, name, size, first, typ)


def find(dir_first, name):
    for e in entries(dir_first):
        if e[5] and e[2] == name:
            return e
    return None


def folder(parts):
    """Первый кластер папки по пути (создаём недостающие)"""
    cur = 0
    for p in parts:
        e = find(cur, p)
        if e is None:
            c = alloc()
            put_sector(DATA + c, b'')
            add_entry(cur, p, 0, c, 2)
            cur = c
        else:
            cur = e[4]
    return cur


parts = [p for p in target.split('/') if p]
parent, name = folder(parts[:-1]), parts[-1]
old = find(parent, name)
if source == '-':                             # удалить: освободить кластеры и запись
    if old:
        free(old[4])
        write_entry(old[0], old[1], '', 0, 0, 0)
        img[FAT * SEC:(FAT + FAT_N) * SEC] = struct.pack('<%dH' % (FAT_N * 256), *fat)
        open(img_path, 'wb').write(img)
        print('    removed %s' % target)
    sys.exit(0)
if old:                                       # старую копию — освободить сразу: образ пишется только в конце,
    free(old[4])                              # так что при "disk is full" ничего не испортится
first = END
prev = END
for off in range(0, len(data), SEC):          # данные — цепочкой кластеров
    c = alloc()
    if prev == END:
        first = c
    else:
        fat[prev] = c
    prev = c
    put_sector(DATA + c, data[off:off + SEC])
if old:
    write_entry(old[0], old[1], name, len(data), first, 1)
else:
    add_entry(parent, name, len(data), first, 1)

img[FAT * SEC:(FAT + FAT_N) * SEC] = struct.pack('<%dH' % (FAT_N * 256), *fat)
open(img_path, 'wb').write(img)
print('    %s -> %s (%d bytes)' % (source, target, len(data)))
