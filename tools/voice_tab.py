# Делает voice_tab.h: синусы для FFT, окно Хэмминга, мел-полосы. python3 tools/voice_tab.py > voice_tab.h
import math
N=256; FS=11025; NB=18
print("/* voice_tab.h — таблицы для voice.c (делает: python3 tools/voice_tab.py > voice_tab.h) */")
print("#define V_N %d\n#define V_NB %d"%(N,NB))
cs=[round(32767*math.cos(2*math.pi*k/N)) for k in range(N//2)]
print("static const short v_cos[%d] = {%s};"%(N//2,",".join(map(str,cs))))
# синус — из косинуса (v_sin(k) = cos(k - N/4)), окно Хэмминга — тоже из него: таблиц меньше (дискета!)
mel=lambda f:2595*math.log10(1+f/700); imel=lambda m:700*(10**(m/2595)-1)
lo,hi=150,4800
pts=[imel(mel(lo)+(mel(hi)-mel(lo))*i/(NB+1)) for i in range(NB+2)]
first=[];cnt=[];w=[]
for b in range(NB):
    a,c,d=pts[b],pts[b+1],pts[b+2]
    ws=[];k0=None
    for k in range(1,N//2):
        f=k*FS/N
        if a<f<d:
            v=(f-a)/(c-a) if f<=c else (d-f)/(d-c)
            if k0 is None:k0=k
            ws.append(max(1,round(255*v)))
        elif k0 is not None and f>=d: break
    if k0 is None: k0=int(c*N/FS); ws=[255]
    first.append(k0);cnt.append(len(ws));w+=ws
print("static const unsigned char v_bfirst[V_NB] = {%s};"%",".join(map(str,first)))
print("static const unsigned char v_bcnt[V_NB] = {%s};"%",".join(map(str,cnt)))
print("static const unsigned char v_bw[%d] = {%s};"%(len(w),",".join(map(str,w))))
