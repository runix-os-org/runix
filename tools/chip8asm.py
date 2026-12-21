#!/usr/bin/env python3
"""chip8asm.py — маленький ассемблер Chip-8 для встроенных игр Runix.
   python3 tools/chip8asm.py pkgs/chip8/*.c8s > pkgs/chip8_roms.h
   Первая строка файла: "; name: Имя | подсказка".
   Синтаксис: метки "имя:", команды как у Cowgod (cls, ret, jp, call, se, sne,
   ld, add, or, and, xor, sub, shr, subn, shl, rnd, drw, skp, sknp),
   "db 1, 0x2F, 0b1010" — байты, "define имя значение"."""
import re, sys

def assemble(src):
    defs, labels, out, fix = {}, {}, [], []
    lines = []
    for raw in src.split('\n'):
        l = raw.split(';')[0].strip()
        while True:
            m = re.match(r'^([A-Za-z_]\w*):\s*(.*)$', l)
            if not m: break
            lines.append(('label', m.group(1))); l = m.group(2).strip()
        if l: lines.append(('op', l))
    def val(t, pc_fix=None):
        t = t.strip()
        if t in defs and not isinstance(defs[t], str): return defs[t]
        if re.match(r'^-?(0x[0-9a-fA-F]+|0b[01]+|\d+)$', t): return int(t, 0) & 0xFFFF
        if pc_fix is not None:
            fix.append((pc_fix, t)); return 0
        raise SystemExit('unknown value: ' + t)
    def reg(t):
        t = t.strip()
        if t in defs and isinstance(defs[t], str): return reg(defs[t])
        t = t.lower()
        if re.match(r'^v[0-9a-f]$', t): return int(t[1], 16)
        return None
    for kind, l in lines:
        if kind == 'label': labels[l] = 0x200 + len(out); continue
        parts = l.split(None, 1)
        op = parts[0].lower(); args = [a.strip() for a in parts[1].split(',')] if len(parts) > 1 else []
        if op == 'define':
            name, v = parts[1].split(None, 1); v = v.strip()
            defs[name] = v.lower() if re.match(r'^[vV][0-9a-fA-F]$', v) else int(v, 0); continue
        if op == 'db':
            for a in args: out.append(val(a) & 0xFF)
            continue
        A = [a.lower() for a in args]
        R = [reg(a) for a in args]
        def emit(w): out.extend([w >> 8 & 0xFF, w & 0xFF])
        pos = len(out)
        def addr(a):
            if a in labels: return labels[a]
            try: return val(a)
            except SystemExit: fix.append((pos, a)); return 0
        if op == 'cls': emit(0x00E0)
        elif op == 'ret': emit(0x00EE)
        elif op == 'jp' and len(A) == 2: emit(0xB000 | addr(args[1]))
        elif op == 'jp': emit(0x1000 | addr(args[0]))
        elif op == 'call': emit(0x2000 | addr(args[0]))
        elif op in ('se', 'sne'):
            if R[1] is not None: emit((0x5000 if op == 'se' else 0x9000) | R[0] << 8 | R[1] << 4)
            else: emit((0x3000 if op == 'se' else 0x4000) | R[0] << 8 | val(args[1]) & 0xFF)
        elif op == 'ld':
            a, b = A
            if a == 'i': emit(0xA000 | addr(args[1]))
            elif a == 'dt': emit(0xF015 | R[1] << 8)
            elif a == 'st': emit(0xF018 | R[1] << 8)
            elif a == 'f': emit(0xF029 | R[1] << 8)
            elif a == 'b': emit(0xF033 | R[1] << 8)
            elif a == '[i]': emit(0xF055 | R[1] << 8)
            elif b == '[i]': emit(0xF065 | R[0] << 8)
            elif b == 'dt': emit(0xF007 | R[0] << 8)
            elif b == 'k': emit(0xF00A | R[0] << 8)
            elif R[1] is not None: emit(0x8000 | R[0] << 8 | R[1] << 4)
            else: emit(0x6000 | R[0] << 8 | val(args[1]) & 0xFF)
        elif op == 'add':
            if A[0] == 'i': emit(0xF01E | R[1] << 8)
            elif R[1] is not None: emit(0x8004 | R[0] << 8 | R[1] << 4)
            else: emit(0x7000 | R[0] << 8 | val(args[1]) & 0xFF)
        elif op in ('or', 'and', 'xor', 'sub', 'shr', 'subn', 'shl'):
            n = {'or': 1, 'and': 2, 'xor': 3, 'sub': 5, 'shr': 6, 'subn': 7, 'shl': 14}[op]
            y = R[1] if len(R) > 1 and R[1] is not None else R[0]
            emit(0x8000 | R[0] << 8 | y << 4 | n)
        elif op == 'rnd': emit(0xC000 | R[0] << 8 | val(args[1]) & 0xFF)
        elif op == 'drw': emit(0xD000 | R[0] << 8 | R[1] << 4 | val(args[2]) & 15)
        elif op == 'skp': emit(0xE09E | R[0] << 8)
        elif op == 'sknp': emit(0xE0A1 | R[0] << 8)
        else: raise SystemExit('unknown op: ' + l)
    for pos, name in fix:
        if name not in labels: raise SystemExit('unknown label: ' + name)
        a = labels[name]
        out[pos] |= a >> 8 & 0x0F; out[pos + 1] = a & 0xFF
    return bytes(out)

roms = []
for path in sys.argv[1:]:
    src = open(path, encoding='utf-8').read()
    m = re.match(r';\s*name:\s*(.*?)\s*\|\s*(.*)', src)
    roms.append((m.group(1), m.group(2).strip(), assemble(src)))
print('/* создано tools/chip8asm.py из pkgs/chip8 (файлы .c8s) — не править руками */')
for i, (n, h, b) in enumerate(roms):
    print('static const unsigned char rom%d[%d] = {' % (i, len(b)))
    for k in range(0, len(b), 16): print('    ' + ', '.join('0x%02X' % x for x in b[k:k + 16]) + ',')
    print('};')
print('static const struct { const char *name, *help; const unsigned char *data; int len; } roms[] = {')
for i, (n, h, b) in enumerate(roms): print('    { "%s", "%s", rom%d, %d },' % (n, h, i, len(b)))
print('};')
print('#define NROMS %d' % len(roms))
