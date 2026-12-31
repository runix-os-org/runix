# LZMA для ядра и модулей (распаковщик — lzma.c). rxl.py ВХОД ВЫХОД -> "RXZ1", размер, "LZ", данные
import sys, lzma, struct
def pack(d):
    f = [{'id': lzma.FILTER_LZMA1, 'dict_size': 1 << 22, 'lc': 3, 'lp': 0, 'pb': 0, 'nice_len': 273, 'mf': lzma.MF_BT4, 'depth': 1000, 'mode': lzma.MODE_NORMAL}]
    return lzma.compress(bytes(d), lzma.FORMAT_RAW, filters=f)
if __name__ == '__main__':
    d = open(sys.argv[1], 'rb').read()
    open(sys.argv[2], 'wb').write(b'RXZ1' + struct.pack('<I', len(d)) + b'LZ' + pack(d))
