import struct,sys
def load(f):
    d=open(f,'rb').read(); n=struct.unpack('>H',d[4:6])[0]; T={}
    for i in range(n):
        t,c,o,l=struct.unpack('>4sIII',d[12+16*i:28+16*i]); T[t.decode()]=d[o:o+l]
    return d[:4],T
def loca(T):
    f=struct.unpack('>h',T['head'][50:52])[0]; L=T['loca']
    return [x*(1 if f else 2) for x in struct.unpack('>%d%s'%(len(L)//(4 if f else 2),'I' if f else 'H'),L)],f
def cmap(T):
    c=T['cmap']; k=struct.unpack('>H',c[2:4])[0]; M={}
    for i in range(k):
        p,e,off=struct.unpack('>HHI',c[4+8*i:12+8*i])
        if struct.unpack('>H',c[off:off+2])[0]!=4: continue
        sc=struct.unpack('>H',c[off+6:off+8])[0]//2; b=off
        g=lambda o,s='H':struct.unpack('>%d%s'%(sc,s),c[b+o:b+o+2*sc])
        en=g(14);st=g(16+2*sc);de=g(16+4*sc);ro=g(16+6*sc)
        for j in range(sc):
            for u in range(st[j],en[j]+1):
                if u==0xffff: continue
                if ro[j]==0: gi=(u+de[j])&0xffff
                else:
                    a=b+16+6*sc+2*j+ro[j]+2*(u-st[j]); gi=struct.unpack('>H',c[a:a+2])[0]; gi=(gi+de[j])&0xffff if gi else 0
                if gi: M[u]=gi
    return M
