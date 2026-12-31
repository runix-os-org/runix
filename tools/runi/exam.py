#!/usr/bin/env python3
"""exam.py [файл.net] - экзамен Руни: живые фразы из exam.txt, которых НЕТ в обучении. Читает "RUNI" (int8) и "RUN2" (4 бита)."""
import sys, os, struct, zlib, re, numpy as np
D = os.path.dirname(os.path.abspath(__file__)); M = 0xFFFFFFFF
IDS = [x.strip()[3:].lower() for x in re.search(r'\{(.*?)\}', open(D + '/../../runi_ids.inc').read()).group(1).split(',')]
def low(c):
    if 65 <= c <= 90: return c + 32
    if 97 <= c <= 122 or 48 <= c <= 57: return c
    if 0x410 <= c <= 0x42F: return c + 32
    if 0x430 <= c <= 0x44F: return c
    if c in (0x401, 0x451): return 0x435
    return c | 0x50 if 0x400 <= c <= 0x4FF else 0
def h(a, c): return ((a ^ c) * 16777619) & M
def feats(s, IN=1536):
    f = []
    for w in ''.join(chr(low(ord(c))) if low(ord(c)) else ' ' for c in s).split():
        L = [ord(c) for c in w]; n = len(L); hw, hp = 2166136261, 2166136268
        for k, c in enumerate(L):
            hw = h(hw, c)
            if k < 5: hp = h(hp, c)
        cand = [hw % IN] + ([h(hp, 99) % IN] if n >= 4 else [])
        for k in range(-1, n - 1):
            if len(cand) >= 60: break
            a = 94 if k < 0 else L[k]; b = L[k + 1]; c = L[k + 2] if k + 2 < n else 36
            cand.append(h(h(h(2166136264, a), b), c) % IN)
        for c in cand:
            if c not in f and len(f) < 160: f.append(c)
    return f
def load(p):
    d = open(p, 'rb').read()
    if d[4:8] == b'RUN3':                               # (4.7) 720 нейронов, веса -1/0/1, куски
        H, K, one, R = struct.unpack('<4i', d[8:24]); n = 1 + (1536 + R - 1) // R
        ln = struct.unpack('<%dI' % n, d[24:24 + 4 * n]); q = 24 + 4 * n; b = []
        for x in ln: b.append(zlib.decompress(d[q:q + x], -15)); q += x
        c = np.frombuffer(b''.join(b[1:]), np.uint8); c = np.stack([c >> s & 3 for s in (0, 2, 4, 6)], 1).reshape(1536, H).astype(int)
        a = b[0]; return np.where(c == 2, -1, c) * 16, np.frombuffer(a, np.int8, K * H).reshape(K, H).astype(int), np.frombuffer(a, np.int16, H, K * H).astype(int), np.frombuffer(a, np.int32, K, K * H + 2 * H).astype(int), one
    d = zlib.decompress(d[8:]) if d[:4] == b'RXZ1' else d
    m, H, K, one = struct.unpack('<4i', d[:16]); q = 16
    if m == 0x494E5552: W1 = np.frombuffer(d, np.int8, 1536 * H, q).reshape(1536, H).astype(int); q += 1536 * H
    else:
        b = np.frombuffer(d, np.uint8, 1536 * H // 2, q); q += 1536 * H // 2
        W1 = np.stack([b & 15, b >> 4], 1).reshape(1536, H).astype(int) - 8
    W2 = np.frombuffer(d, np.int8, K * H, q).reshape(K, H).astype(int); q += K * H
    b1 = np.frombuffer(d, np.int16, H, q).astype(int); q += 2 * H
    return W1, W2, b1, np.frombuffer(d, np.int32, K, q).astype(int), one
if __name__ == '__main__':
    W1, W2, b1, b2, one = load(sys.argv[1] if len(sys.argv) > 1 else D + '/../../runi2.net')
    TH = float(os.environ.get('TH', '1.5')); n = ok = sure = wrong = 0
    for l in (x for e in (['exam.txt', 'exam2.txt'] if '-2' not in sys.argv else ['exam2.txt']) for x in open(D + '/' + e, encoding='utf-8')) if '-3' not in sys.argv else open(D + '/exam3.txt', encoding='utf-8'):
        t, *ph = l.rstrip('\n').split('|')
        for p in ph:
            L = W2 @ np.maximum(b1 + W1[feats(p)].sum(0), 0) + b2; o = np.argsort(-L); g = IDS[o[0]]; mg = (L[o[0]] - L[o[1]]) / one
            n += 1; ok += g == t; a = g if mg >= TH else 'unknown'; sure += a == t; wrong += a != t and a != 'unknown'
            if '-v' in sys.argv and a != t: print(f'   {p}: надо {t}, ответ {g} ({mg:.1f})')
    print(f'нейронов {len(b1)}: угадано {ok} из {n} ({100*ok/n:.0f}%); с порогом уверенности верно {sure} ({100*sure/n:.0f}%), сделает не то {wrong}')
