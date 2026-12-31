# wrap.py ОТКУДА... КУДА — копии заголовков C с пометкой extern "C" (для C++). Вокруг #include пометка снимается:
# за ним может прийти заголовок самой библиотеки C++.
import os, sys
TOP = '#ifndef RX_CB\n#ifdef __cplusplus\n#define RX_CB extern "C" {\n#define RX_CE }\n#else\n#define RX_CB\n#define RX_CE\n#endif\n#endif\nRX_CB\n'
for src, dst in ((sys.argv[1], sys.argv[3]), (sys.argv[2], sys.argv[4])):
    for d, _, fs in os.walk(src):
        o = os.path.join(dst, os.path.relpath(d, src)); os.makedirs(o, exist_ok=True)
        for f in fs:
            out = []
            for l in open(os.path.join(d, f), encoding="utf-8").read().split("\n"):
                out += ["RX_CE", l, "RX_CB"] if l.lstrip().startswith("#include") else [l]
            open(os.path.join(o, f), "w", encoding="utf-8").write(TOP + "\n".join(out) + "\nRX_CE\n")
