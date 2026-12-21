# Переводы: keys_*.txt (английский, по строке) + XX_setup.txt / XX_core.txt (переводы в том же порядке)
# -> ../../lang_XX.txt (строки "английский<TAB>перевод"). Уже переведённое не трогаем.
import os, sys
here = os.path.dirname(os.path.abspath(__file__))
root = os.path.join(here, '..', '..')
names = {'ru': 'русский', 'uk': 'украинский', 'de': 'немецкий', 'fr': 'французский', 'es': 'испанский', 'it': 'итальянский', 'pt': 'португальский',
         'pl': 'польский', 'nl': 'нидерландский', 'tr': 'турецкий', 'cs': 'чешский', 'sv': 'шведский', 'ro': 'румынский', 'hu': 'венгерский',
         'id': 'индонезийский', 'sw': 'суахили', 'be': 'белорусский', 'bg': 'болгарский', 'kk': 'казахский',
         'zh': 'китайский', 'ja': 'японский', 'ko': 'корейский', 'hi': 'хинди', 'bn': 'бенгальский', 'ar': 'арабский', 'fa': 'персидский',
         'ur': 'урду', 'he': 'иврит', 'el': 'греческий', 'th': 'тайский', 'vi': 'вьетнамский', 'ka': 'грузинский', 'hy': 'армянский',
         'am': 'амхарский', 'fi': 'финский', 'da': 'датский', 'nb': 'норвежский', 'hr': 'хорватский', 'sr': 'сербский'}
def lines(p): return [l.rstrip('\n') for l in open(p, encoding='utf-8')]
for code in names:
    if code in ('uk', 'de', 'fr', 'es'): continue      # их собирает tools/mklang.py из tools/lang/XX.txt (номер строки lang_ru.txt)
    out = os.path.join(root, 'lang_%s.txt' % code)
    have = {}
    text = ''
    if os.path.exists(out):
        text = open(out, encoding='utf-8').read()
        for l in text.split('\n'):
            if '\t' in l and not l.startswith('#'): have[l.split('\t')[0]] = 1
    else:
        text = '# Перевод интерфейса Runix: английский<TAB>%s (UTF-8). Сборка кладёт файл в /sys/%s.txt.\n' % (names[code], code)
    added = 0
    for part in ('setup', 'core'):
        tp = os.path.join(here, '%s_%s.txt' % (code, part))
        if not os.path.exists(tp): continue
        keys = lines(os.path.join(here, 'keys_%s.txt' % part)); tr = lines(tp)
        if len(keys) != len(tr): sys.exit('%s: %d keys, %d translations' % (tp, len(keys), len(tr)))
        for k, t in zip(keys, tr):
            if k in have or not t.strip(): continue
            if not text.endswith('\n'): text += '\n'
            text += '%s\t%s\n' % (k, t); have[k] = 1; added += 1
    open(out, 'w', encoding='utf-8').write(text)
    print(code, 'added', added)
