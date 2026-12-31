#!/usr/bin/env python3
"""pack.py — дописать разговор (chat.txt) в хвост runi2.net: сеть, zlib(текст), u32 где начало, u32 размер, "CHAT"."""
import os, struct, zlib
D = os.path.dirname(os.path.abspath(__file__)); P = D + '/../../runi2.net'
d = open(P, 'rb').read()
if d[-4:] == b'CHAT': d = d[:struct.unpack('<I', d[-12:-8])[0]]
t = '\n'.join(l.strip() for l in open(D + '/chat.txt', encoding='utf-8') if l.strip() and l[0] != '#') + '\n'
def forms(w):                                            # формы названия элемента
    if w == 'железо': return None
    if w[-2:] == 'ий': f = [w] + [w[:-1] + e for e in ('я', 'и', 'ю')]
    elif w[-1] == 'о': f = [w[:-1] + e for e in ('о', 'а', 'е', 'у')]
    elif w[-1] == 'а': f = [w[:-1] + e for e in ('а', 'ы', 'е', 'у')]
    elif w[-1] == 'ь' and w in ('медь', 'ртуть'): f = [w, w[:-1] + 'и']
    elif w == 'свинец': f = ['свинец', 'свинца', 'свинце']
    elif w == 'марганец': f = ['марганец', 'марганца', 'марганце']
    elif w[-1] == 'ь': f = [w] + [w[:-1] + e for e in ('я', 'е')]
    else: f = [w] + [w + e for e in ('а', 'е', 'у')]
    return '/'.join(x + '=' for x in f)
E = []
for i, l in enumerate(open(D + '/elements.txt', encoding='utf-8').read().strip().split('\n')):
    s, w, f = l.split(' ', 2); W = w[0].upper() + w[1:]
    E.append(f"?{forms(w) or 'железо=/железа= элемент/металл/хими'}|{W} ({s}), элемент номер {i + 1}: {f}.")
    E.append(f"?элемент {i + 1}=|Номер {i + 1} - {w} ({s}).")
assert len(E) == 236
t = t.replace('~да=', '\n'.join(E) + '\n~да=', 1)
for l in t.split('\n'):
    for a in l.split('|')[1:]: assert 0 < len(a.encode()) < 480, l
t = t.encode() + b'\0'; z = zlib.compress(t, 9)
o = d + z + struct.pack('<II', len(d), len(t)) + b'CHAT'
assert len(t) <= 0x28000 and len(t) + len(z) <= 0x44000, (len(o), len(t))
open(P, 'wb').write(o); print('разговор:', len(t), 'байт, сжатый', len(z), '; весь файл', len(o))
