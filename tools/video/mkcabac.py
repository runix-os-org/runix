# mkcabac.py — таблицы CABAC стандарта H.264 (9.3.1.1, 9.3.3.2) из текста FFmpeg -> h264_cabac_tab.inc
import re, sys
src = sys.argv[1]
def nums(text):
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S); text = re.sub(r'//[^\n]*', '', text)
    return [int(x) for x in re.findall(r'-?\d+', text)]
c = open(src + '/cabac.c').read()
body = c[c.index('ff_h264_cabac_tables)'):]
body = body[body.index('{') + 1: body.index('};')]
t = nums(body)
lps = [[t[512 + q * 128 + s * 2] & 255 for q in range(4)] for s in range(64)]
assert lps[0] == [128, 176, 208, 240] and lps[63] == [2, 2, 2, 2], lps[0]
ml = t[1024:1024 + 256]
trans_lps = []
for s in range(64):
    r = ml[127 - (2 * s)]            # из состояния 2s+0 по LPS
    trans_lps.append(r >> 1)
spec = [0,0,1,2,2,4,4,5,6,7,8,9,9,11,11,12,13,13,15,15,16,16,18,18,19,19,21,21,22,22,23,24,24,25,26,26,27,27,28,29,29,30,30,30,31,32,32,33,33,33,34,34,35,35,35,36,36,36,37,37,37,38,38,63]
assert trans_lps == spec, (trans_lps, spec)
h = open(src + '/h264_cabac.c').read()
def table(name):
    i = h.index(name); j = h.index('{', i); depth = 0
    for k in range(j, len(h)):
        if h[k] == '{': depth += 1
        elif h[k] == '}':
            depth -= 1
            if depth == 0: return nums(h[j:k + 1])
I = table('cabac_context_init_I'); PB = table('cabac_context_init_PB')
assert len(I) == 2048 and len(PB) == 3 * 2048, (len(I), len(PB))
o = ['/* h264_cabac_tab.inc — сделан tools/video/mkcabac.py (таблицы стандарта H.264). Не править руками. */']
o.append('static const unsigned char cab_lps[64][4] = {' + ','.join('{%s}' % ','.join(map(str, r)) for r in lps) + '};')
o.append('static const unsigned char cab_tlps[64] = {' + ','.join(map(str, trans_lps)) + '};')
NCTX = 436                            # кадры 4:2:0: 0..435 (дальше — поля и 4:4:4, их Runix не играет)
o.append('static const signed char cab_init[4][%d][2] = {' % NCTX)
for tab in [I] + [PB[k * 2048:(k + 1) * 2048] for k in range(3)]:
    o.append('{' + ','.join('{%d,%d}' % (tab[i * 2], tab[i * 2 + 1]) for i in range(NCTX)) + '},')
o.append('};')
# смещения 8x8 (кадры): significant_coeff_flag и last
def arr(name):
    i = h.index(name); j = h.index('{', i); k = h.index('};', j); return nums(h[j:k])
sig8 = arr('significant_coeff_flag_offset_8x8[2][63]')[:63]
last8 = [0] + [1] * 15 + [2] * 16 + [3] * 8 + [4] * 8 + [5] * 4 + [6] * 4 + [7] * 4 + [8] * 4   # таблица 9-43, кадры
assert len(last8) == 64
o.append('static const unsigned char cab_sig8[64] = {' + ','.join(map(str, sig8 + [0])) + '};')
o.append('static const unsigned char cab_last8[64] = {' + ','.join(map(str, last8)) + '};')
open(sys.argv[2], 'w').write('\n'.join(o) + '\n')
print('ok', len(sig8), len(last8), sig8[:10], last8[:10])
