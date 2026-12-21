# Карта мира для установщика: суша (Natural Earth 110m, общественное достояние)
# -> биты W x H, равнопромежуточная проекция. Пишет worldmap.inc.
import json, sys
src, out = sys.argv[1], sys.argv[2]
W, H = 80, 38
LAT0, LAT1 = 80.0, -58.0
g = json.load(open(src))
polys = []
for f in g['features']:
    geom = f['geometry']
    if geom['type'] == 'Polygon': polys.append(geom['coordinates'])
    else: polys += geom['coordinates']
def inside(x, y, ring):
    c = False; n = len(ring)
    for i in range(n):
        x1, y1 = ring[i]; x2, y2 = ring[i - 1]
        if (y1 > y) != (y2 > y) and x < (x2 - x1) * (y - y1) / (y2 - y1) + x1: c = not c
    return c
def land(lon, lat):
    for p in polys:
        if inside(lon, lat, p[0]) and not any(inside(lon, lat, h) for h in p[1:]): return True
    return False
rows = []
for j in range(H):
    row = []
    for i in range(W):
        hit = 0
        for dx, dy in ((0.25, 0.25), (0.75, 0.25), (0.25, 0.75), (0.75, 0.75), (0.5, 0.5)):
            lon = -180 + (i + dx) * 360.0 / W
            lat = LAT0 - (j + dy) * (LAT0 - LAT1) / H
            if land(lon, lat): hit += 1
        row.append(1 if hit >= 2 else 0)
    rows.append(row)
with open(out, 'w') as f:
    f.write('/* worldmap.inc: суша %dx%d (Natural Earth 110m, общественное достояние), широта %g..%g; делает tools/mkmap.py */\n' % (W, H, LAT0, LAT1))
    f.write('#define MAP_W %d\n#define MAP_H %d\n#define MAP_LAT0 %d\n#define MAP_LAT1 %d\n' % (W, H, int(LAT0), int(LAT1)))
    f.write('static const unsigned char worldmap[MAP_H][MAP_W / 8] = {\n')
    for r in rows:
        bs = [sum(r[k * 8 + b] << (7 - b) for b in range(8)) for k in range(W // 8)]
        f.write('    { ' + ', '.join('0x%02X' % b for b in bs) + ' },\n')
    f.write('};\n')
for r in rows: print(''.join('#' if v else '.' for v in r))
