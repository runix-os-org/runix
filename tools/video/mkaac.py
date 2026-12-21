# mkaac.py — таблицы AAC (ISO/IEC 14496-3: коды Хаффмана, полосы частот) из текста FFmpeg -> aac_tab.inc
import re, sys
t = open(sys.argv[1] + '/aactab.c').read()
def nums(x):
    x = re.sub(r'/\*.*?\*/', '', x, flags=re.S); x = re.sub(r'//[^\n]*', '', x)
    return [int(v, 0) for v in re.findall(r'0x[0-9a-fA-F]+|\d+', x)]
def arr(name):
    m = re.search(r'\b' + re.escape(name) + r'\s*\[[^\]]*\]\s*=\s*\{(.*?)\};', t, re.S)
    return nums(m.group(1))
o = ['/* aac_tab.inc — сделан tools/video/mkaac.py (таблицы стандарта AAC). Не править руками. */']
sizes = [81, 81, 81, 81, 81, 81, 64, 64, 169, 169, 289]
for k in range(1, 12):
    c, b = arr('codes%d' % k), arr('bits%d' % k)
    assert len(c) == sizes[k - 1] and len(b) == sizes[k - 1], k
    o.append('static const unsigned short aac_codes%d[%d] = {%s};' % (k, len(c), ','.join(map(str, c))))
    o.append('static const unsigned char aac_bits%d[%d] = {%s};' % (k, len(b), ','.join(map(str, b))))
sc, sb = arr('ff_aac_scalefactor_code'), arr('ff_aac_scalefactor_bits')
assert len(sc) == 121 and len(sb) == 121
o.append('static const unsigned int aac_sf_code[121] = {%s};' % ','.join(map(str, sc)))
o.append('static const unsigned char aac_sf_bits[121] = {%s};' % ','.join(map(str, sb)))
nl, ns = arr('ff_aac_num_swb_1024'), arr('ff_aac_num_swb_128')
o.append('static const unsigned char aac_nswb_long[13] = {%s};' % ','.join(map(str, nl[:13])))
o.append('static const unsigned char aac_nswb_short[13] = {%s};' % ','.join(map(str, ns[:13])))
longs = ['96', '96', '64', '48', '48', '32', '24', '24', '16', '16', '16', '8', '8']
shorts = ['96', '96', '96', '48', '48', '48', '24', '24', '16', '16', '16', '8', '8']
for s in sorted(set(longs)):
    v = arr('swb_offset_1024_' + s); o.append('static const unsigned short aac_swb_l_%s[%d] = {%s};' % (s, len(v), ','.join(map(str, v))))
for s in sorted(set(shorts)):
    v = arr('swb_offset_128_' + s); o.append('static const unsigned short aac_swb_s_%s[%d] = {%s};' % (s, len(v), ','.join(map(str, v))))
o.append('static const unsigned short *const aac_swb_long[13] = {%s};' % ','.join('aac_swb_l_' + s for s in longs))
o.append('static const unsigned short *const aac_swb_short[13] = {%s};' % ','.join('aac_swb_s_' + s for s in shorts))
tl, ts = arr('ff_tns_max_bands_1024'), arr('ff_tns_max_bands_128')
o.append('static const unsigned char aac_tns_long[13] = {%s};' % ','.join(map(str, tl[:13])))
o.append('static const unsigned char aac_tns_short[13] = {%s};' % ','.join(map(str, ts[:13])))
open(sys.argv[2], 'w').write('\n'.join(o) + '\n')
print('ok', nl[:13], ns[:13], tl[:13], ts[:13])
