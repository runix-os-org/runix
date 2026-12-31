# rzip.py — compress(d): как zlib.compress(d, 9), но плотнее (tools/rzip.c). Результат проверяется распаковкой;
# что-то не так — обычный zlib. Готовое помнит в build/rzcache: второй раз не жмёт. (4.6)
import hashlib, os, subprocess, zlib
C = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def compress(d, level=9):
    z = zlib.compress(d, 9)
    if len(d) < 64 or len(d) > 3 << 20: return z          # огромное (образ раздела) — обычным
    try:
        b, src, cache = C + '/build/rzip', C + '/tools/rzip.c', C + '/build/rzcache'
        os.makedirs(cache, exist_ok=True)
        if not os.path.exists(b) or os.path.getmtime(b) < os.path.getmtime(src):
            subprocess.run(['cc', '-O2', '-w', src, '-o', b + '.%d' % os.getpid(), '-lm'], check=True); os.replace(b + '.%d' % os.getpid(), b)
        k = cache + '/' + hashlib.sha256(d).hexdigest()
        if not os.path.exists(k):
            t = k + '.%d' % os.getpid()
            open(t + 'i', 'wb').write(d); subprocess.run([b, t + 'i', t], check=True); os.remove(t + 'i'); os.replace(t, k)
        r = open(k, 'rb').read()
        if zlib.decompress(r) == d and len(r) < len(z): return r
    except Exception as e: print('    rzip:', e)
    return z
