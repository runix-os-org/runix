# Маленький шрифт Юникода для Runix (с 3.0): из GNU Unifont (OFL/GPL) берём только
# буквы, которые встречаются в переводах интерфейса (lang_*.txt), и арабские формы.
# Пишет uni.fnt ("RUF1", число, записи по 36 байт: u16 код, u8 флаги (1 — широкая 16,
# 2 — значок поверх прошлой буквы), s8 сдвиг значка, 32 байта рисунка 16 строк)
# и uni_ar.inc (арабские буквы: формы отдельно/в конце/в начале/в середине).
import gzip, glob, sys, struct, unicodedata, os
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
hexf = os.path.join(root, 'ports_src/unifont/unifont_all.hex.gz')
comb = os.path.join(root, 'ports_src/unifont/combining.txt')
glyph = {}
for l in gzip.open(hexf, 'rt'):
    cp, h = l.strip().split(':')
    cp = int(cp, 16)
    if cp < 0x10000: glyph[cp] = h
offs = {}
for l in open(comb):
    if ':' in l:
        a, b = l.strip().split(':'); offs[int(a, 16)] = int(b)
need = set()
for f in glob.glob(os.path.join(root, 'lang_*.txt')) + glob.glob(os.path.join(root, 'tools/i18n/full/*.txt')):   # (3.0) и полные переводы (пакеты Магазина)
    for l in open(f, encoding='utf-8'):
        if l.startswith('#') or ('\t' not in l and '/full/' not in f.replace(os.sep, '/')): continue
        for ch in (l.split('\t', 1)[1] if '\t' in l else l).rstrip('\n'):
            if ord(ch) >= 0x80: need.add(ord(ch))
for ch in open(os.path.join(root, 'lang.c'), encoding='utf-8').read():   # названия языков (на своём языке)
    if ord(ch) >= 0x80 and ord(ch) < 0x10000 and not (0x400 <= ord(ch) <= 0x4FF and ord(ch) not in (0x492,0x493,0x49A,0x49B,0x4A2,0x4A3,0x4AE,0x4AF,0x4B0,0x4B1,0x4BA,0x4BB,0x4D8,0x4D9,0x4E8,0x4E9,0x40E,0x45E)): need.add(ord(ch))
# арабские формы (FB50..FDFF, FE70..FEFF): нужны те, что строятся из букв переводов
ar = {}
for cp in list(range(0xFB50, 0xFE00)) + list(range(0xFE70, 0xFF00)):
    try: d = unicodedata.decomposition(chr(cp))
    except ValueError: continue
    if not d.startswith('<'): continue
    kind, rest = d.split(' ', 1)
    parts = rest.split()
    if kind in ('<isolated>', '<final>', '<initial>', '<medial>') and len(parts) == 1:
        base = int(parts[0], 16)
        ar.setdefault(base, [0, 0, 0, 0])[('<isolated>', '<final>', '<initial>', '<medial>').index(kind)] = cp
lamalef = {}
for cp in range(0xFEF5, 0xFEFD):
    kind, rest = unicodedata.decomposition(chr(cp)).split(' ', 1)
    a = int(rest.split()[1], 16)
    lamalef.setdefault(a, [0, 0])[0 if kind == '<isolated>' else 1] = cp
for base, forms in ar.items():
    if base in need:
        for f in forms:
            if f: need.add(f)
for a, (i, f) in lamalef.items():
    if 0x644 in need and a in need: need.update([i, f])
need |= {0x25A1, 0xFFFD}                      # квадратик — для букв, которых нет
out = []
for cp in sorted(need):
    if cp not in glyph: continue
    h = glyph[cp]
    wide = len(h) == 64
    bits = bytes.fromhex(h)
    if not wide: bits = bits + bytes(16)
    flags = (1 if wide else 0) | (2 if unicodedata.category(chr(cp)) in ('Mn', 'Me') else 0)
    out.append(struct.pack('<HBb', cp, flags, max(-128, min(127, offs.get(cp, 0)))) + bits)
data = b'RUF1' + struct.pack('<I', len(out)) + b''.join(out)
open(sys.argv[1], 'wb').write(data)
with open(sys.argv[2], 'w') as f:
    f.write('/* uni_ar.inc: арабские буквы -> формы (отдельно, в конце, в начале, в середине); делает tools/mkfont.py */\n')
    f.write('static const unsigned short ar_forms[][5] = {\n')
    for base in sorted(ar):
        f.write('    { 0x%04X, 0x%04X, 0x%04X, 0x%04X, 0x%04X },\n' % (base, *ar[base]))
    f.write('};\nstatic const unsigned short ar_lamalef[][3] = {\n')
    for a in sorted(lamalef): f.write('    { 0x%04X, 0x%04X, 0x%04X },\n' % (a, *lamalef[a]))
    f.write('};\n')
print('glyphs', len(out), 'bytes', len(data), 'arabic letters', len(ar))
