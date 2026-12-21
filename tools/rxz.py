# Сжать файл в формат Runix RXZ1: "RXZ1", размер (4 байта), zlib. Использование: rxz.py ВХОД ВЫХОД
import sys, zlib, struct
d = open(sys.argv[1], 'rb').read()
open(sys.argv[2], 'wb').write(b'RXZ1' + struct.pack('<I', len(d)) + zlib.compress(d, 9))
