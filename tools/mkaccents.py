#!/usr/bin/env python3
"""(4.5) Добавляет в fonts/*.ttf польские, чешские, турецкие, венгерские, румынские и казахские буквы: составные —
из букв и значков, которые в шрифте уже есть (š = s + перевёрнутая шапочка от ê). Запуск один раз: python3 tools/mkaccents.py"""
import struct, sys, os, unicodedata
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ttfio import *
BASE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'fonts')
SRC = os.environ.get('FONT_SRC', BASE)
NEW = "№ąćęłńśźżĄĆĘŁŃŚŹŻčďěňřšťůžČĎĚŇŘŠŤŮŽğışĞİŞőűŐŰăĂșțȘȚđĐәғқңөұүһӘҒҚҢӨҰҮҺ"
for name in ('DejaVuSans', 'DejaVuSans-Bold', 'DejaVuSansMono'):
    ver, T = load(os.path.join(SRC, name + '.ttf')); L, lf = loca(T); M = cmap(T); G = T['glyf']
    glyphs = [G[L[i]:L[i + 1]] for i in range(len(L) - 1)]
    nh = struct.unpack('>H', T['hhea'][34:36])[0]; H = T['hmtx']
    adv = [struct.unpack('>H', H[4 * min(i, nh - 1):4 * min(i, nh - 1) + 2])[0] for i in range(len(glyphs))]
    lsb = [struct.unpack('>h', H[4 * i + 2:4 * i + 4] if i < nh else H[4 * nh + 2 * (i - nh):4 * nh + 2 * (i - nh) + 2])[0] for i in range(len(glyphs))]
    bb = lambda g: struct.unpack('>4h', glyphs[g][2:10])
    def comps(ch):
        b = glyphs[M[ord(ch)]]; p = 10; o = []
        while 1:
            f, g = struct.unpack('>HH', b[p:p + 4]); o.append(g); p += 4 + (4 if f & 1 else 2) + (2 if f & 8 else 4 if f & 0x40 else 8 if f & 0x80 else 0)
            if not f & 0x20: return o
    part = lambda ch, base: next(x for x in comps(ch) if x != M[ord(base)])     # порядок частей в шрифтах разный
    circ, acute, ring, breve, ced = part('ê', 'e'), part('á', 'a'), part('å', 'a'), part('й', 'и'), part('ç', 'c')
    dotl = next(x for x in comps('í') if x != acute)
    g = lambda ch: M[ord(ch)]
    def make(parts, a):
        """parts: (глиф, где середина x, низ y, масштаб x, масштаб y) или (глиф, None...) — на месте"""
        body = b''; X0 = Y0 = 9999; X1 = Y1 = -9999
        for i, (gi, cx, y, sx, sy) in enumerate(parts):
            x0, y0, x1, y1 = bb(gi); xs = sorted((x0 * sx, x1 * sx)); ys = sorted((y0 * sy, y1 * sy))
            dx = 0 if cx is None else round(cx - (xs[0] + xs[1]) / 2); dy = 0 if y is None else round(y - ys[0])
            X0 = min(X0, xs[0] + dx); X1 = max(X1, xs[1] + dx); Y0 = min(Y0, ys[0] + dy); Y1 = max(Y1, ys[1] + dy)
            fl = 3 | (0x20 if i < len(parts) - 1 else 0) | (0x40 if (sx, sy) != (1, 1) else 0)
            body += struct.pack('>HHhh', fl, gi, dx, dy) + (struct.pack('>hh', round(sx * 16384), round(sy * 16384)) if (sx, sy) != (1, 1) else b'')
        r = struct.pack('>5h', -1, int(X0), int(Y0), int(X1), int(Y1)) + body
        return r + b'\0' * (-len(r) % 4), a, int(X0)
    out = 0
    for ch in NEW:
        if ord(ch) in M: continue
        up = ch.isupper(); d = unicodedata.normalize('NFD', ch); sm = lambda gi: (gi, None, None, 1, 1)
        if len(d) == 2:
            b = dotl if d[0] == 'i' else g(d[0]); x0, y0, x1, y1 = bb(b); mid = (x0 + x1) / 2; top = 1262 + (373 if up else 0); w = adv[b]
            k = d[1]
            if ch in 'ďť': p = [sm(b), (g(','), min(x1 + 90, w - 60) if name.endswith('Mono') else x1 + 130, 1120, .7, .8)]; w = w if name.endswith('Mono') else w + 160
            elif k == '\u030c': p = [sm(b), (circ, mid, top, 1, -1)]
            elif k == '\u0301': p = [sm(b), (acute, mid + 60, top, 1, 1)]
            elif k == '\u0307': p = [sm(b), (g('.'), mid, top + 40, .9, .8)]
            elif k == '\u0306': p = [sm(b), (breve, mid, top, 1, 1)]
            elif k == '\u030a': p = [sm(b), (ring, mid, top - 20, 1, 1)]
            elif k == '\u030b': p = [sm(b), (acute, mid - 120, top, .8, 1), (acute, mid + 200, top, .8, 1)]
            elif k == '\u0328': p = [sm(b), (ced, x1 - 190, bb(ced)[1], -1, 1)]
            elif k == '\u0327': p = [sm(b), (ced, mid, bb(ced)[1], 1, 1)]
            elif k == '\u0326': p = [sm(b), (g(','), mid - 20, -440, .75, .65)]
            else: raise SystemExit('? ' + ch)
        else:
            bar = lambda b, y, sx=1, cx=None: (g('-'), (bb(b)[0] + bb(b)[2]) / 2 if cx is None else cx, y, sx, .8)
            if ch == '№':                                   # N и маленькое º справа
                b = g('N'); o = g('º'); w0 = adv[b]
                p = [sm(b), (o, w0 + (bb(o)[2] - bb(o)[0]) / 2, 600, 1, 1)]
                gl, a, l = make(p, w0 + bb(o)[2] - bb(o)[0] + 120)
                M[ord(ch)] = len(glyphs); glyphs.append(gl); adv.append(a); lsb.append(l); out += 1
                continue
            if ch == 'ı': b = dotl; p = [sm(b)]
            elif ch in 'łŁ': b = g('l' if ch == 'ł' else 'L'); x0, y0, x1, y1 = bb(b); p = [sm(b), (g('/'), (x0 + x1) / 2 if ch == 'ł' else x0 + 130, 520, .85, .32)]
            elif ch == 'đ': b = g('d'); p = [sm(b), bar(b, 1230, 1.1, bb(b)[2] - 90)]
            elif ch == 'Đ': b = g('Ð'); p = [sm(b)]
            elif ch in 'әӘ': b = g('e') if ch == 'ә' else g('Є'); p = [(b, (bb(b)[0] + bb(b)[2]) / 2, bb(b)[1], -1, -1)]; \
                p = p if ch == 'ә' else [(g('e'), adv[g('О')] / 2, -29, -1.3, -1.3)]; b = b if ch == 'ә' else g('О')
            elif ch in 'ғҒ': b = g('г' if ch == 'ғ' else 'Г'); p = [sm(b), bar(b, 440 if ch == 'ғ' else 640, 1.1, bb(b)[0] + 180)]
            elif ch in 'қҚңҢ': b = g({'қ': 'к', 'Қ': 'К', 'ң': 'н', 'Ң': 'Н'}[ch]); p = [sm(b), (g(','), bb(b)[2] - 40, -330, .8, .75)]
            elif ch in 'өӨ': b = g('о' if ch == 'ө' else 'О'); x0, y0, x1, y1 = bb(b); d0 = bb(g('—')); p = [sm(b), (g('—'), (x0 + x1) / 2, (y0 + y1) / 2 - (d0[3] - d0[1]) / 2, (x1 - x0) * .85 / (d0[2] - d0[0]), 1)]
            elif ch in 'ұҰүҮ':
                Y = g('Y'); lo = ch in 'ұү'; b = g('у') if lo else Y; m = adv[b] / 2
                p = [(Y, m, -380, .82, 1.0)] if lo else [sm(Y)]
                if ch in 'ұҰ': p.append((g('-'), m, 60 if lo else 440, 1.1, .8))
            elif ch in 'һҺ': b = g('h'); p = [sm(b)]
            w = adv[b]
        gl, a, l = make(p, w)
        M[ord(ch)] = len(glyphs); glyphs.append(gl); adv.append(a); lsb.append(l); out += 1
    if not out: print(name, 'уже есть'); continue
    # собрать таблицы
    gf = b''; lo = [0]
    for x in glyphs: gf += x + b'\0' * (-len(x) % 2); lo.append(len(gf))
    T['glyf'] = gf; assert len(gf) < 131072
    T['loca'] = struct.pack('>%dH' % len(lo), *[x // 2 for x in lo]); T['head'] = T['head'][:50] + struct.pack('>h', 0) + T['head'][52:]
    T['maxp'] = T['maxp'][:4] + struct.pack('>H', len(glyphs)) + T['maxp'][6:]
    n = 1 if len(set(adv)) == 1 else len(glyphs)
    T['hmtx'] = b''.join(struct.pack('>Hh', adv[i], lsb[i]) if i < n else struct.pack('>h', lsb[i]) for i in range(len(glyphs)))
    T['hhea'] = T['hhea'][:34] + struct.pack('>H', n)
    seg = []
    for u in sorted(M):
        if seg and u == seg[-1][1] + 1 and M[u] - u == seg[-1][2]: seg[-1][1] = u
        else: seg.append([u, u, M[u] - u])
    seg.append([0xffff, 0xffff, 1]); s = len(seg); sr = 1
    while sr * 2 <= s: sr *= 2
    import math
    c4 = struct.pack('>7H', 4, 16 + 8 * s, 0, 2 * s, 2 * sr, int(math.log2(sr)), 2 * s - 2 * sr) + struct.pack('>%dH' % s, *[x[1] for x in seg]) + b'\0\0' + struct.pack('>%dH' % s, *[x[0] for x in seg]) + struct.pack('>%dH' % s, *[x[2] & 0xffff for x in seg]) + b'\0' * 2 * s
    T['cmap'] = struct.pack('>HHHHI', 0, 1, 3, 1, 12) + c4
    names = sorted(T); k = len(names); sr = 1
    while sr * 2 <= k: sr *= 2
    head = ver + struct.pack('>4H', k, sr * 16, int(math.log2(sr)), k * 16 - sr * 16); off = 12 + 16 * k; dirs = b''; body = b''
    for t in names:
        x = T[t] + b'\0' * (-len(T[t]) % 4); cs = sum(struct.unpack('>%dI' % (len(x) // 4), x)) & 0xffffffff
        dirs += struct.pack('>4sIII', t.encode(), cs, off + len(body), len(T[t])); body += x
    open(os.path.join(BASE, name + '.ttf'), 'wb').write(head + dirs + body)
    print(name, 'добавлено', out, 'размер', len(head + dirs + body))
