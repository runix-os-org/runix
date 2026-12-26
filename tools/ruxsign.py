#!/usr/bin/env python3
"""(4.5) tools/ruxsign.py ВЫХОД файл.rux ... — подписанный список встроенных программ (/sys/rux.sig).
   "RUXSIG2\\n", число программ (2 байта), по 17 байт: 16 байт SHA-256 .rux и байт прав, подпись RSA-2048 (256 байт).
   Права — строка "RUNIX-RIGHTS: var net files" в исходнике prog/ИМЯ.c или prog64/ИМЯ.c:
   var — свои рекорды в /var и /mac/Runix-records, net — интернет, files — файлы пользователя (не системные),
   all — без песочницы. Нет строки — прав нет (только своя папка и файлы, названные в команде).
   Ключ — тот же, что у ядра и обновлений (keys/sign.pem или $RUNIX_KEY). Без ключа списка нет:
   тогда все .rux считаются программами неизвестного автора (клетка, kguard.c)."""
import sys, os, re, hashlib, struct, subprocess, tempfile
key = os.environ.get('RUNIX_KEY') or 'keys/sign.pem'
out, files = sys.argv[1], sys.argv[2:]
if os.path.exists(out): os.remove(out)
if not os.path.exists(key): print('    ВНИМАНИЕ: нет ключа — программы .rux без подписи (все будут в клетке)'); sys.exit(0)
BITS = {'var': 1, 'files': 2, 'net': 4, 'all': 0x80}
def rights(f):
    n = os.path.basename(f)[:-4]
    for d in ('prog', 'prog64'):
        p = os.path.join(d, n + '.c')
        if os.path.exists(p):
            m = re.search(r'RUNIX-RIGHTS:([a-z ]*)', open(p, encoding='utf-8', errors='replace').read())
            return sum(BITS[w] for w in m[1].split()) if m else 0
    return 0
body = b'RUXSIG2\n' + struct.pack('<H', len(files)) + b''.join(hashlib.sha256(open(f, 'rb').read()).digest()[:16] + bytes([rights(f)]) for f in files)
with tempfile.NamedTemporaryFile(delete=False) as t: t.write(body)
sig = subprocess.run(['openssl', 'dgst', '-sha256', '-sign', key, t.name], capture_output=True, check=True).stdout
os.remove(t.name)
assert len(sig) == 256 and len(body) + 256 <= 0x800, 'ruxsign: список не влезает в 2 КБ'
open(out, 'wb').write(body + sig)
print('    программы подписаны: %s (%d шт., %d байт)' % (out, len(files), len(body) + 256))
