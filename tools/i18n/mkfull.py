#!/usr/bin/env python3
# mkfull.py — полные переводы (Runix 3.0) для Магазина: lang_XX.txt (главные строки)
# + tools/i18n/full/XX.txt (остальные, по порядку keys_full.txt) -> repo/lang-XX.rxz
# и строки для repo/index.txt. Ставит пакет: /sys/XX.full — ядро берёт его вместо /sys/XX.txt.
import os, sys, zlib, struct
root = os.path.join(os.path.dirname(__file__), '..', '..')
keys = [l.rstrip('\n') for l in open(os.path.join(root, 'tools/i18n/keys_full.txt'), encoding='utf-8')]
keys4 = [l.rstrip('\n') for l in open(os.path.join(root, 'tools/i18n/keys_eu4.txt'), encoding='utf-8')]   # uk de fr es: только то, чего нет в их файле
NAMES = {'uk': 'Ukrainian', 'de': 'German', 'fr': 'French', 'es': 'Spanish', 'ru': 'Russian',
         'sw': 'Swahili', 'be': 'Belarusian', 'bg': 'Bulgarian', 'kk': 'Kazakh', 'bn': 'Bengali', 'fa': 'Persian', 'ur': 'Urdu', 'he': 'Hebrew',
         'el': 'Greek', 'th': 'Thai', 'ka': 'Georgian', 'hy': 'Armenian', 'am': 'Amharic', 'fi': 'Finnish', 'da': 'Danish', 'nb': 'Norwegian',
         'hr': 'Croatian', 'sr': 'Serbian','it': 'Italian', 'pt': 'Portuguese', 'pl': 'Polish', 'tr': 'Turkish', 'zh': 'Chinese', 'ja': 'Japanese', 'ar': 'Arabic', 'hi': 'Hindi',
         'nl': 'Dutch', 'cs': 'Czech', 'sv': 'Swedish', 'ro': 'Romanian', 'hu': 'Hungarian', 'id': 'Indonesian', 'ko': 'Korean', 'vi': 'Vietnamese'}
out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, 'repo')
fdir = os.path.join(root, 'tools/i18n/full')
index = []
for fn in sorted(os.listdir(fdir)):
    code = fn[:-4]
    tr = [l.rstrip('\n') for l in open(os.path.join(fdir, fn), encoding='utf-8')]
    kk = keys4 if code in ('uk', 'de', 'fr', 'es') else keys
    if len(tr) != len(kk): sys.exit('%s: %d lines, need %d' % (fn, len(tr), len(kk)))
    base = open(os.path.join(root, 'lang_%s.txt' % code), encoding='utf-8').read().rstrip('\n') + '\n'
    have = {l.split('\t')[0] for l in base.split('\n') if '\t' in l}
    add = ''.join('%s\t%s\n' % (k, t) for k, t in zip(kk, tr) if k not in have and t)
    d = (base + add).encode('utf-8')
    open(os.path.join(out, 'lang-%s.rxz' % code), 'wb').write(b'RXZ1' + struct.pack('<I', len(d)) + zlib.compress(d, 9))
    index.append('lang-%s|3.0|Full %s translation of Runix (all windows and messages)|file=lang-%s.rxz' % (code, NAMES.get(code, code), code))
print('\n'.join(index))
