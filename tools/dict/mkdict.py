# mkdict.py — словарь для переводчика Runix (4.1): /sys/dict.rxz
# Источники (скачать в папку SRC): FreeDict eng-rus и rus-eng (dictd, из Викисловаря, CC BY-SA),
# частоты слов FrequencyWords en_50k.txt, ru_50k.txt (MIT).
# Использование: python3 mkdict.py SRC ВЫХОД.txt   (потом tools/rxz.py -> dict.rxz)
import gzip, sys, re, os, collections
SRC, OUT = sys.argv[1], sys.argv[2]
NEN, NRU, LIMIT = 16000, 40000, 0xF8000          # слов в каждую сторону; весь текст — меньше 1 МБ

def b64(s):
    a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
    v = 0
    for c in s: v = v * 64 + a.index(c)
    return v
def load(d):
    data = gzip.open(d + '.dict.dz').read()
    out = collections.defaultdict(list)
    for line in open(d + '.index', encoding='utf-8'):
        w, o, l = line.rstrip('\n').split('\t')
        if w.startswith('00database'): continue
        out[w.lower()].append(data[b64(o):b64(o) + b64(l)].decode('utf-8'))
    return out
def clean(s): return s.replace('́', '').replace('̀', '').replace('ё', 'е').strip()
def senses(entries, ru_side):
    """списки переводов по значениям"""
    res = []
    for e in entries:
        lines = e.split('\n')[1:]
        for i, l in enumerate(lines):
            l = re.sub(r'^\s*\d+\.\s*', '', l).strip()
            if not l: continue
            has_cyr = bool(re.search('[а-яА-Я]', l))
            if has_cyr != ru_side: continue
            # строка переводов — до толкования; у eng-rus переводы русские, у rus-eng — английские
            words = [clean(x) for x in re.split(r'[,;]', l) if clean(x)]
            words = [re.sub(r'\s*\d+\.?$', '', w).strip() for w in words]
            words = [w for w in words if w and len(w) <= 30 and not re.search(r'[()\[\]<>/=+0-9]', w)]
            if words: res.append(words)
    return res

ER = load(os.path.join(SRC, 'eng-rus/eng-rus/eng-rus'))
RE_ = load(os.path.join(SRC, 'rus-eng/rus-eng/rus-eng'))
def freq(f):
    r = {}
    for i, l in enumerate(open(f, encoding='utf-8')):
        w = l.split()[0].replace('ё', 'е')
        r.setdefault(w, i)
    return r
FEN, FRU = freq(os.path.join(SRC, 'en_50k.txt')), freq(os.path.join(SRC, 'ru_50k.txt'))
RE2 = {clean(k): v for k, v in RE_.items()}

def best(word, sens, back, fr):
    sc = collections.Counter()
    for k, s in enumerate(sens):
        for j, c in enumerate(s):
            sc[c] += 3 - min(j, 2) * 0.5 + (1 if k == 0 else 0) * 0.2
    for c in list(sc):
        b = back.get(c)
        if b:
            bs = senses(b, back is ER)
            flat = [x for s in bs for x in s]
            if word in flat: sc[c] += 4 - min(flat.index(word), 3)
        f = fr.get(c.split()[0] if ' ' in c else c)
        if f is not None: sc[c] += 3 * (1 - f / 50000)
        if ' ' in c: sc[c] -= 1.5
    return [c for c, _ in sc.most_common(3)]

core = {}
for l in open(os.path.join(os.path.dirname(__file__), 'core.txt'), encoding='utf-8'):
    l = l.rstrip('\n')
    if not l or l.startswith('#'): continue
    a, b = l.split('\t')
    core[a] = b

en, ru = {}, {}
for w, f in sorted(FEN.items(), key=lambda x: x[1]):
    if len(en) >= NEN: break
    if not re.fullmatch(r"[a-z][a-z'-]*", w) or w not in ER: continue
    t = best(w, senses(ER[w], True), RE2, FRU)
    if t: en[w] = ', '.join(t)
for w, f in sorted(FRU.items(), key=lambda x: x[1]):
    if len(ru) >= NRU: break
    if not re.fullmatch(r"[а-я-]+", w) or w not in RE2: continue
    t = best(w, senses(RE2[w], False), ER, FEN)
    if t: ru[w] = ', '.join(t)
inv = collections.defaultdict(list)                       # обратные пары из англо-русского: "красивый" -> beautiful
for w in sorted(en, key=lambda x: FEN.get(x, 99999)):
    for k, r in enumerate(en[w].split(', ')):
        if re.fullmatch(r"[а-я-]+", r) and w not in inv[r] and len(inv[r]) < 3 and k < 2: inv[r].append(w)
for r, ws in inv.items():
    if r not in ru: ru[r] = ', '.join(ws)
for d in (en, ru):                                          # без повторов вида "love, Love"
    for k, v in d.items():
        seen, o = set(), []
        for x in v.split(', '):
            if x.lower() not in seen: seen.add(x.lower()); o.append(x)
        d[k] = ', '.join(o)
for k, v in core.items():                                   # свои: местоимения, быть, предлоги, фразы
    (ru if re.search('[а-я]', k) else en)[k] = v

size = sum(len(k) + len(v) + 2 for d in (en, ru) for k, v in d.items())   # примерно, байт (русские — по 1 байту на букву)
for w in sorted(RE2, key=lambda x: (len(x), x)):            # остальные русские слова словаря (по одному переводу), пока есть место
    if len(ru) >= NRU or len(en) + len(ru) >= 54000 or size > LIMIT - 20000: break
    if w in ru or not re.fullmatch(r"[а-я]+", w) or len(w) > 16: continue
    t = best(w, senses(RE2[w], False), ER, FEN)
    if t: ru[w] = t[0]; size += len(w) + len(t[0]) + 2
# Runix: русские буквы — один байт (cyr.c: cyr_index)
code = {}
def cyr_index(c):
    if 0xA0 <= c <= 0xAF: return c - 0xA0
    if 0xBD <= c <= 0xC7: return 16 + c - 0xBD
    if 0xCE <= c <= 0xD3: return 27 + c - 0xCE
    if 0xDE <= c <= 0xF9: return 33 + c - 0xDE
    if 0xFB <= c <= 0xFF: return 33 + 28 + c - 0xFB
    return -1
for c in range(256):
    i = cyr_index(c)
    if i < 0: continue
    small, k = i >= 33, i % 33
    cp = 0x401 if k == 6 else 0x410 + (k - 1 if k > 6 else k)
    if small: cp = 0x451 if cp == 0x401 else cp + 0x20
    code[chr(cp)] = c
def enc(s):
    o = bytearray()
    for ch in s:
        if ch in code: o.append(code[ch])
        elif ord(ch) < 128: o.append(ord(ch))
    return bytes(o)
def block(d):
    rows = sorted((enc(k), enc(v)) for k, v in d.items())
    return b''.join(k + b'\t' + v + b'\n' for k, v in rows if k and v)
INFO = (b'#INFO Runix Translator dictionary. Made from FreeDict eng-rus and rus-eng (wikdict.com, from Wiktionary), '
        b'license CC BY-SA 3.0 - this file is under the same license. Word frequencies: FrequencyWords by Hermit Dave (MIT).\n')
while True:
    data = INFO + b'#EN\n' + block(en) + b'#RU\n' + block(ru)
    if len(data) <= LIMIT: break
    for d in (en, ru):                                      # велико — выкинуть самые редкие
        for k in list(d)[-500:]:
            if k not in core: del d[k]
open(OUT, 'wb').write(data)
print('dict: EN %d, RU %d words, %d bytes' % (len(en), len(ru), len(data)))
for w in ['go', 'house', 'cat', 'beautiful', 'run', 'world', 'love', 'computer', 'water']: print(w, '->', en.get(w))
for w in ['дом', 'идти', 'кошка', 'красивый', 'мир', 'любовь', 'вода', 'компьютер', 'говорить']: print(w, '->', ru.get(w))
