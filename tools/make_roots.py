#!/usr/bin/env python3
"""make_roots.py — собрать список доверенных корневых сертификатов для Runix.

Берём корни из системного хранилища macOS (тех же, кому доверяет Safari),
и для каждого записываем в roots.bin: SHA-256 имени (subject), тип ключа и
сам открытый ключ. Формат:
    "RROOTS1\\0", число корней (4 байта)
    для каждого: 32 байта хеш имени, 1 байт тип (1 RSA, 2 P-256, 3 P-384),
                 2 байта длина + ключ1 (RSA: n, EC: 04||x||y),
                 2 байта длина + ключ2 (RSA: e, EC: пусто)
"""
import subprocess, base64, hashlib, struct, sys

def der(b, i):
    tag = b[i]; l = b[i + 1]; h = 2
    if l & 0x80:
        n = l & 0x7F; l = int.from_bytes(b[i + 2:i + 2 + n], 'big'); h += n
    return tag, i + h, l, i + h + l          # тег, начало содержимого, длина, следующий

OID_RSA = bytes.fromhex('2a864886f70d010101')
OID_EC = bytes.fromhex('2a8648ce3d0201')
OID_P256 = bytes.fromhex('2a8648ce3d030107')
OID_P384 = bytes.fromhex('2b81040022')

def parse(cert):
    _, c, l, _ = der(cert, 0)                 # Certificate
    _, t, tl, _ = der(cert, c)                # TBSCertificate
    i = t
    if cert[i] == 0xA0: i = der(cert, i)[3]   # версия
    i = der(cert, i)[3]                       # серийный номер
    i = der(cert, i)[3]                       # алгоритм
    i = der(cert, i)[3]                       # issuer
    i = der(cert, i)[3]                       # validity
    s0 = i; i = der(cert, i)[3]; subject = cert[s0:i]
    _, k, kl, _ = der(cert, i)                # SubjectPublicKeyInfo
    _, a, al, an = der(cert, k)               # AlgorithmIdentifier
    _, o, ol, on = der(cert, a)
    oid = cert[o:o + ol]
    _, bs, bl, _ = der(cert, an)              # BIT STRING
    key = cert[bs + 1:bs + bl]
    if oid == OID_RSA:
        _, sq, sl, _ = der(key, 0)
        _, n, nl, nn = der(key, sq)
        _, e, el, _ = der(key, nn)
        return subject, 1, key[n:n + nl], key[e:e + el]
    if oid == OID_EC:
        _, p, pl, _ = der(cert, on)
        curve = cert[p:p + pl]
        if curve == OID_P256 and len(key) == 65: return subject, 2, key, b''
        if curve == OID_P384 and len(key) == 97: return subject, 3, key, b''
    return None

pem = subprocess.run(['security', 'find-certificate', '-a', '-p',
                      '/System/Library/Keychains/SystemRootCertificates.keychain'],
                     capture_output=True, text=True).stdout if sys.platform == 'darwin' else \
      open('/etc/ssl/certs/ca-certificates.crt', encoding='ascii', errors='ignore').read()   # Linux: пакет ca-certificates
certs = []
for block in pem.split('-----END CERTIFICATE-----'):
    if '-----BEGIN CERTIFICATE-----' in block:
        b64 = block.split('-----BEGIN CERTIFICATE-----')[1]
        certs.append(base64.b64decode(''.join(b64.split())))
out = bytearray(b'RROOTS1\0')
entries = 0
body = bytearray()
for c in certs:
    try:
        r = parse(c)
    except Exception:
        r = None
    if not r: continue
    subject, typ, k1, k2 = r
    body += hashlib.sha256(subject).digest() + bytes([typ]) + struct.pack('>H', len(k1)) + k1 + struct.pack('>H', len(k2)) + k2
    entries += 1
out += struct.pack('>I', entries) + body
open(sys.argv[1] if len(sys.argv) > 1 else 'roots.bin', 'wb').write(out)
print("    roots.bin: %d trusted roots, %d bytes" % (entries, len(out)))
