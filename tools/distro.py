#!/usr/bin/env python3
"""tools/distro.py — своя система на базе Runix (вызывает make_os.sh).
   distro.py stage НАСТРОЙКИ ПАПКА   копия исходников в ПАПКУ с именем, цветами, логотипом и программами из distro.conf
   distro.py image ОБРАЗ             (в этой копии) положить на образ my/files и настройки по умолчанию
Основные исходники не меняются. Имя подставляется только в строки, которые видит человек."""
import sys, os, re, glob, shutil, struct, subprocess, json
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEYS = 'NAME VERSION CODENAME AUTHOR LANGUAGE TITLE_COLOR BUTTON_COLOR BACKGROUND_TOP BACKGROUND_BOTTOM DARK_PANEL DARK_WINDOWS BIG_FONT WALLPAPER LOGO PROGRAMS WITHOUT UPDATE_URL'.split()
WALLS = 'none flower ball atom saturn night mountains picture dawn sea hills dunes'.split()
VGA = [(0,0,0),(0,0,170),(0,170,0),(0,170,170),(170,0,0),(170,0,170),(170,85,0),(170,170,170),(85,85,85),(85,85,255),(85,255,85),(85,255,255),(255,85,85),(255,85,255),(255,255,85),(255,255,255)]

def die(t): sys.exit('distro.conf: ' + t)

def read_conf(path):
    c = dict.fromkeys(KEYS, '')
    for n, line in enumerate(open(path, encoding='utf-8'), 1):
        line = line.strip()
        if not line or line.startswith('#'): continue
        if '=' not in line: die('строка %d: нужно ИМЯ = значение / expected NAME = value' % n)
        k, v = (x.strip() for x in line.split('=', 1))
        if k not in c: die('строка %d: не знаю настройку / unknown setting: %s' % (n, k))
        c[k] = v
    def ok(k, rx, why):
        if not re.fullmatch(rx, c[k]): die('%s = "%s": %s' % (k, c[k], why))
    ok('NAME', r'[A-Za-z][A-Za-z0-9 -]{0,11}', 'до 12 знаков: латинские буквы, цифры, пробел, дефис / up to 12: Latin letters, digits, space, hyphen')
    c['VERSION'] = c['VERSION'] or '1.0'; ok('VERSION', r'\d{1,3}(\.\d{1,3}){1,2}', 'например / for example 1.0')
    c['CODENAME'] = c['CODENAME'] or 'First'; ok('CODENAME', r'[A-Za-z0-9 -]{1,12}', 'до 12 латинских букв / up to 12 Latin letters')
    c['AUTHOR'] = c['AUTHOR'] or 'Me'; ok('AUTHOR', r'[A-Za-z0-9 ._-]{1,16}', 'до 16 латинских букв / up to 16 Latin letters')
    if c['UPDATE_URL']:
        ok('UPDATE_URL', r'https?://[A-Za-z0-9./_~:-]{3,70}', 'адрес https://.../'); c['UPDATE_URL'] = c['UPDATE_URL'].rstrip('/') + '/'
    for k, d in (('TITLE_COLOR', '#2B5CE6'), ('BUTTON_COLOR', '#2B5CE6'), ('BACKGROUND_TOP', '#10204A'), ('BACKGROUND_BOTTOM', '#3C78C8')):
        c[k] = c[k] or d; ok(k, r'#[0-9A-Fa-f]{6}', 'цвет вида / a colour like #2B5CE6')
        c[k] = tuple(bytes.fromhex(c[k][1:]))
    for k in ('DARK_PANEL', 'DARK_WINDOWS', 'BIG_FONT'):
        c[k] = (c[k] or 'no').lower(); ok(k, 'yes|no', 'yes или / or no'); c[k] = c[k] == 'yes'
    return c

def brand(text, name):
    """Runix -> имя в видимом тексте. Не трогаем: пути (Runix-records, ~/Runix), User-Agent (Runix/4.5), строку "Based on Runix"."""
    return re.sub(r'(?:(?<![A-Za-z0-9/])|(?<=\\[nrt]))(?<!Based on )Runix(?![A-Za-z0-9/]|-[a-z])', name, text)

def brand_c(text, name):
    # комментарии и #include пропускаем, меняем только внутри "..."
    rx = re.compile(r'/\*.*?\*/|//[^\n]*|^[ \t]*#[ \t]*include[^\n]*|\'(?:\\.|[^\'\\\n])\'|"(?:\\.|[^"\\\n])*"', re.S | re.M)
    return rx.sub(lambda m: brand(m[0], name) if m[0][0] == '"' else m[0], text)

def logo(c, src):
    from PIL import Image, ImageDraw, ImageFont
    if c['LOGO']:
        p = os.path.join(ROOT, c['LOGO'])
        if not os.path.exists(p): die('LOGO: нет файла / no such file: ' + c['LOGO'])
        im = Image.open(p).convert('RGBA'); im.thumbnail((32, 32), Image.LANCZOS)
        t = Image.new('RGBA', (32, 32), (0, 0, 0, 0)); t.paste(im, ((32 - im.width) // 2, (32 - im.height) // 2)); im = t
    else:
        r = c['BUTTON_COLOR']; big = Image.new('RGBA', (256, 256), (0, 0, 0, 0)); d = ImageDraw.Draw(big)
        d.ellipse((8, 8, 247, 247), fill=tuple(x * 6 // 10 for x in r) + (255,)); d.ellipse((20, 20, 235, 235), fill=r + (255,))
        f = ImageFont.truetype(os.path.join(ROOT, 'fonts', 'DejaVuSans-Bold.ttf'), 170); ch = c['NAME'][0].upper()
        b = d.textbbox((0, 0), ch, font=f); ink = (0, 0, 0, 255) if sum(r) > 560 else (255, 255, 255, 255)
        d.text((128 - (b[0] + b[2]) / 2, 128 - (b[1] + b[3]) / 2), ch, font=f, fill=ink); im = big.resize((32, 32), Image.LANCZOS)
    q = im.convert('RGB').quantize(15); pal = (q.getpalette() + [0] * 45)[:45]; pal = [(0, 0, 0)] + [tuple(pal[i:i + 3]) for i in range(0, 45, 3)]
    px = [0 if im.getpixel((x, y))[3] < 128 else q.getpixel((x, y)) + 1 for y in range(32) for x in range(32)]
    near = [min(range(16), key=lambda v: sum((a - b) ** 2 for a, b in zip(VGA[v], p))) for p in pal]
    arr = lambda v: ','.join(map(str, v))
    open(os.path.join(src, 'ownlogo.inc'), 'w').write('static const unsigned char own_px[512] = {%s};\nstatic const unsigned char own_pal[16][3] = {%s};\nstatic const unsigned char own_vga[16] = {%s};\n'
        % (arr(px[i] << 4 | px[i + 1] for i in range(0, 1024, 2)), ','.join('{%d,%d,%d}' % p for p in pal), arr(near)))

def stage(conf, dst):
    c = read_conf(conf)
    langs = re.search(r'codes\[LANG_N\] = \{(.*?)\};', open(os.path.join(ROOT, 'lang.c'), encoding='utf-8').read(), re.S)[1]
    langs = re.findall(r'"([a-z]{2})"', langs); c['LANGUAGE'] = c['LANGUAGE'] or 'en'
    if c['LANGUAGE'] not in langs: die('LANGUAGE: есть / known: ' + ' '.join(langs))
    if os.path.exists(dst):
        if not os.path.exists(os.path.join(dst, '.runix-stage')): sys.exit('%s: это не папка сборки, не трогаю' % dst)
        shutil.rmtree(dst)
    skip = shutil.ignore_patterns('.git', '.github', 'build', 'build64', 'build-os', 'out', 'keys', 'repo', 'elf-archive', '*.img', '*.iso', '__pycache__', 'my', 'docs', 'distros')
    shutil.copytree(ROOT, dst, ignore=skip); open(os.path.join(dst, '.runix-stage'), 'w').close()
    n = c['NAME']
    # имя в тексте
    for p in [x for g in ('*.c', '*.inc', '*.h', 'ext2/*.c', 'ext2/*.inc', 'ext2/*.h', 'prog/*.c', 'prog64/*.c') for x in glob.glob(os.path.join(dst, g))]:
        s = open(p, encoding='utf-8', errors='surrogateescape').read(); t = brand_c(s, n)
        if t != s: open(p, 'w', encoding='utf-8', errors='surrogateescape').write(t)
    for p in [x for g in ('lang_*.txt', 'tools/lang/*.txt', 'efi/*.txt', 'make_iso.sh') for x in glob.glob(os.path.join(dst, g))]:
        s = open(p, encoding='utf-8').read()
        t = s.replace("'Runix Live CD", "'%s Live CD" % n).replace(': Runix starts', ': %s starts' % n) if p.endswith('.sh') else brand(s, n)
        if t != s: open(p, 'w', encoding='utf-8').write(t)
    # свои программы и список встроенных
    my = os.path.join(ROOT, 'my')
    builtin = sorted(os.path.basename(p)[:-2] for p in glob.glob(os.path.join(dst, 'prog', '*.c')))
    lst = lambda k: re.split(r'[ ,]+', c[k].strip()) if c[k].strip() else []
    want = builtin if c['PROGRAMS'].strip().lower() in ('', 'all') else lst('PROGRAMS')
    for x in want + lst('WITHOUT'):
        if x not in builtin: die('нет программы / no such program: %s. Есть / known: %s' % (x, ' '.join(builtin)))
    want = [x for x in want if x not in lst('WITHOUT')] or ['hello']
    for x in builtin:
        if x not in want: os.remove(os.path.join(dst, 'prog', x + '.c'))
    for p in glob.glob(os.path.join(my, 'prog', '*.c')): shutil.copy(p, os.path.join(dst, 'prog')); want.append(os.path.basename(p)[:-2])
    for p in glob.glob(os.path.join(my, 'prog', 'icons', '*.png')): shutil.copy(p, os.path.join(dst, 'prog', 'icons'))
    if os.path.isdir(os.path.join(my, 'files')): shutil.copytree(os.path.join(my, 'files'), os.path.join(dst, 'my', 'files'), ignore=shutil.ignore_patterns('.*'))
    # обои
    w = c['WALLPAPER'] or 'None'
    if w.lower() in WALLS and w.lower() not in ('ball', 'picture'): wall = WALLS.index(w.lower())
    else:
        p = os.path.join(ROOT, w)
        if not os.path.exists(p): die('WALLPAPER: нет таких обоев и нет такого файла / no such wallpaper or file: ' + w)
        shutil.copy(p, os.path.join(dst, 'wall.img')); wall = WALLS.index('picture')
    logo(c, dst)
    # свой ключ: им подписаны ядро, программы и обновления этой системы
    key = os.environ['RUNIX_KEY']
    if not os.path.exists(key):
        os.makedirs(os.path.dirname(key), exist_ok=True)
        old = os.umask(0o077); subprocess.run(['openssl', 'genrsa', '-out', key, '2048'], check=True, stderr=subprocess.DEVNULL); os.umask(old)
        print('Создан ключ вашей системы / your key: %s\n  Сохраните его и никому не давайте / keep it, never share it' % key)
    mod = subprocess.run(['openssl', 'rsa', '-in', key, '-noout', '-modulus'], check=True, capture_output=True, text=True).stdout.strip().split('=')[1]
    if len(mod) != 512: die('ключ должен быть RSA-2048 / the key must be RSA-2048: ' + key)
    open(os.path.join(dst, 'ownkey.inc'), 'w').write('static const u8 own_n[256] = {%s};\n' % ','.join(map(str, bytes.fromhex(mod))))
    import datetime
    q = lambda s: json.dumps(s)
    open(os.path.join(dst, 'distro.h'), 'w').write('/* сделано из distro.conf (tools/distro.py) */\n#define DISTRO_OWN_KEY 1\n#define DISTRO_LOGO 1\n'
        '#define RUNIX_VERSION %s\n#define RUNIX_DATE %s\n#define RUNIX_ELEMENT %s\n#define RUNIX_SYMBOL "%s"\n#define RUNIX_AUTHOR %s\n#define DISTRO_UPDATE_URL %s\n#define DISTRO_HOST %s\n'
        % (q(c['VERSION']), q(datetime.date.today().strftime('%d.%m.%Y')), q(c['CODENAME']), n[:2], q(c['AUTHOR']), q(c['UPDATE_URL']), q(n.lower().replace(' ', '-'))))
    open(os.path.join(dst, 'distro.volume'), 'w').write(re.sub(r'[^A-Z0-9]', '_', n.upper()))
    sett = {28: 10, 31: wall, 42: langs.index(c['LANGUAGE']), 43: int(c['DARK_WINDOWS']), 44: int(c['BIG_FONT']), 92: int(c['DARK_PANEL'])}
    for at, k, div in ((80, 'TITLE_COLOR', 1), (83, 'BUTTON_COLOR', 1), (86, 'BACKGROUND_TOP', 4), (89, 'BACKGROUND_BOTTOM', 4)):
        for i in range(3): sett[at + i] = c[k][i] // div
    json.dump(sett, open(os.path.join(dst, 'distro.json'), 'w'))
    print('%s %s: программы / programs: %s' % (n, c['VERSION'], ' '.join(want)))

def image(img):
    def put(to, src):
        if subprocess.run([sys.executable, 'tools/fsput.py', img, to, src], stdout=subprocess.DEVNULL).returncode:
            sys.exit('Нет места на образе для / no room for %s. Уберите программы (WITHOUT) или уменьшите файл / leave out programs or make the file smaller' % to)
    if os.path.exists('wall.img'): put('/sys/wall.img', 'wall.img')
    for d, _, fs in os.walk('my/files'):
        for f in sorted(fs): p = os.path.join(d, f); put('/' + os.path.relpath(p, 'my/files').replace(os.sep, '/'), p)
    with open(img, 'r+b') as f:
        f.seek(51200); s = bytearray(f.read(512))
        if s[:8] != b'RUNIXFS1': s = bytearray(512); s[:8] = b'RUNIXFS1'
        for k, v in json.load(open('distro.json')).items(): s[int(k)] = v
        f.seek(51200); f.write(s)

if len(sys.argv) == 4 and sys.argv[1] == 'stage': stage(sys.argv[2], sys.argv[3])
elif len(sys.argv) == 3 and sys.argv[1] == 'image': image(sys.argv[2])
else: sys.exit(__doc__)
