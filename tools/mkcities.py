# tools/countries.txt -> cities.inc (таблица городов для clock.c): 193 страны ООН
import sys
rows = [l.rstrip('\n').split('|') for l in open(sys.argv[1], encoding='utf-8') if l.strip() and not l.startswith('#')]
with open(sys.argv[2], 'w') as f:
    f.write('/* cities.inc: делает tools/mkcities.py из tools/countries.txt (193 страны ООН). Не править руками. */\n')
    for name, country, tz, dst, lat, lon, lang in rows:
        q = int(round(float(tz) * 4))
        f.write('    { "%s", "%s", %d, %s, %d, %d, "%s" },\n' % (name.replace('"', '\\"'), country.replace('"', '\\"'), q, dst, round(float(lat) * 10), round(float(lon) * 10), lang))
print(len(rows), 'cities')
