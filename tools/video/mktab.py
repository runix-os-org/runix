# mktab.py — таблицы H.264 (числа из стандарта) из текста исходников FFmpeg -> h264_tab.inc.
# Код FFmpeg не компилируется и не запускается: берём только массивы чисел.
import re, sys
src = sys.argv[1]
text = {f: open(f'{src}/{f}').read() for f in ['h264_cavlc.c', 'h264data.c', 'h264_loopfilter.c']}
def arr(name, f):
    m = re.search(r'\b' + name + r'\s*(\[[^=]*\])\s*=\s*\{(.*?)\};', text[f], re.S)
    body = re.sub(r'/\*.*?\*/', '', m.group(2), flags=re.S)
    body = re.sub(r'//[^\n]*', '', body)
    dims = [int(x) for x in re.findall(r'\[\s*(\d+)\s*\]', m.group(1).replace('4*17', '68').replace('4*5', '20'))]
    toks = re.findall(r'\{|\}|-?(?:0x[0-9a-fA-F]+|\d+)', body)
    if '{' not in toks: return [int(x, 0) for x in toks]
    rows, cur = [], None                     # вложенные строки {..},{..}: дополнить каждую нулями до длины строки
    for t in toks:
        if t == '{': cur = []
        elif t == '}': rows.append(cur); cur = None
        elif cur is not None: cur.append(int(t, 0))
    w = dims[-1]
    return [v for r in rows for v in (r + [0] * (w - len(r)))]
out = ['/* h264_tab.inc — сделан tools/video/mktab.py (таблицы стандарта H.264). Не править руками. */']
def emit(cname, nums, typ='unsigned char'):
    out.append(f'static const {typ} {cname}[{len(nums)}] = {{' + ','.join(map(str, nums)) + '};')
for n in ['chroma_dc_coeff_token_len', 'chroma_dc_coeff_token_bits', 'coeff_token_len', 'coeff_token_bits',
          'total_zeros_len', 'total_zeros_bits', 'chroma_dc_total_zeros_len', 'chroma_dc_total_zeros_bits', 'run_len', 'run_bits']:
    emit('t_' + n, arr(n, 'h264_cavlc.c'))
emit('t_intra_cbp', arr('ff_h264_golomb_to_intra4x4_cbp', 'h264data.c'))
emit('t_inter_cbp', arr('ff_h264_golomb_to_inter_cbp', 'h264data.c'))
emit('t_chroma_qp', list(range(30)) + [29,30,31,32,32,33,34,34,35,35,36,36,37,37,37,38,38,38,39,39,39,39])   # стандарт, таблица 8-15
a, b, tc = arr('alpha_table', 'h264_loopfilter.c'), arr('beta_table', 'h264_loopfilter.c'), arr('tc0_table', 'h264_loopfilter.c')
emit('t_alpha', a[52:104]); emit('t_beta', b[52:104]); emit('t_tc0', tc[52*4:104*4], 'signed char')
open(sys.argv[2], 'w').write('\n'.join(out) + '\n')
for l in out[1:]: print(l[:100])
