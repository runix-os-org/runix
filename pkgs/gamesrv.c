/* ruinst: 1.1 | Game server: play tic-tac-toe, four in a row, checkers and chess between phones and computers in a browser */
/* rxz */
/* ============================================================
   gamesrv — (4.3) игровой сервер. Пакет Магазина. Порт 8600.

     gamesrv        работать (для сервера — службой:
                    server service add gamesrv)

   Открыть в браузере (телефон, компьютер, Runix):
   http://АДРЕС:8600/ — выбрать игру и комнату. Кто зашёл первым,
   играет первым; второй — соперник; остальные смотрят.
   Игры: крестики-нолики, 4 в ряд, шашки, шахматы.
   В шашках и шахматах сервер, как настоящая доска, правила не
   проверяет — играйте честно :)

   Сервер хранит доски (до 12 комнат) в памяти и раздаёт их;
   браузеры спрашивают раз в секунду, что изменилось.
   ============================================================ */
#include "srv.h"

#define PORT 8600
#define NR 12
static struct room { char name[20], game[8], board[70], p[2][20]; u32 key[2]; int turn, ver, used; u32 t; } rm[NR];
static char req[4096];
static int req_n, body_at, served;
static u32 seed = 12345;
static u32 rnd32(void) { seed = seed * 1103515245u + 12345u + (u32)ticks(); return seed; }

static const char *start_board(const char *g)
{
    if (!sncmp(g, "ttt", 4)) return ".........";
    if (!sncmp(g, "c4", 3)) return "..........................................";
    if (!sncmp(g, "chk", 4)) return ".b.b.b.bb.b.b.b..b.b.b.b................w.w.w.w..w.w.w.ww.w.w.w.";
    return "rnbqkbnrpppppppp................................PPPPPPPPRNBQKBNR";
}
static int ok_game(const char *g) { return !sncmp(g, "ttt", 4) || !sncmp(g, "c4", 3) || !sncmp(g, "chk", 4) || !sncmp(g, "chess", 6); }
static struct room *find(const char *name, const char *game)
{
    for (int i = 0; i < NR; i++) if (rm[i].used && !sncmp(rm[i].name, name, 20)) return &rm[i];
    if (!game || !ok_game(game)) return 0;
    int o = 0;                                            /* новая: свободная или самая старая */
    for (int i = 0; i < NR; i++) { if (!rm[i].used) { o = i; break; } if (rm[i].t < rm[o].t) o = i; }
    struct room *r = &rm[o];
    memset(r, 0, sizeof *r);
    r->used = 1; scpy(r->name, name, 20); scpy(r->game, game, 8); scpy(r->board, start_board(game), 70);
    r->t = (u32)ticks();
    return r;
}
static void clean(char *s) { for (; *s; s++) if (*s == '|' || *s == '<' || *s == '>' || *s == '&' || *s == '"' || (u8)*s < 32) *s = '_'; }

static void api(const char *path, const char *q)
{
    char room[24], game[10], name[24], v[80], out[300];
    form(q, "room", room, sizeof room); clean(room);
    form(q, "game", game, sizeof game);
    if (!sncmp(path, "/api/rooms", 11)) {
        static char l[1200]; int k = 0;
        for (int i = 0; i < NR; i++) if (rm[i].used) k += fmt(l + k, sizeof l - k, "%s|%s|%s|%s\n", rm[i].name, rm[i].game, rm[i].p[0], rm[i].p[1]);
        l[k] = 0;
        http_text(200, "OK", "text/plain; charset=utf-8", l);
        return;
    }
    if (!room[0]) { http_text(400, "Bad", "text/plain", "room?\n"); return; }
    struct room *r = find(room, !sncmp(path, "/api/join", 10) ? game : 0);
    if (!r) { http_text(404, "Not Found", "text/plain", "no room\n"); return; }
    r->t = (u32)ticks();
    if (!sncmp(path, "/api/join", 10)) {                   /* сесть за доску: ответ "СТОРОНА|КЛЮЧ" (0 — зритель) */
        form(q, "name", name, sizeof name); clean(name);
        if (!name[0]) scpy(name, "?", sizeof name);
        int side = 0;
        for (int s = 0; s < 2 && !side; s++) if (!r->p[s][0]) { scpy(r->p[s], name, 20); r->key[s] = rnd32() | 1; side = s + 1; }
        r->ver++;
        fmt(out, sizeof out, "%d|%u|%s", side, side ? r->key[side - 1] : 0, r->game);
        http_text(200, "OK", "text/plain; charset=utf-8", out);
        return;
    }
    int side = 0;
    { char k[20]; form(q, "key", k, sizeof k); u32 kv = 0; for (char *c = k; *c >= '0' && *c <= '9'; c++) kv = kv * 10 + *c - '0';
      for (int s = 0; s < 2; s++) if (kv && r->key[s] == kv) side = s + 1; }
    if (!sncmp(path, "/api/move", 10)) {                   /* ход: новая доска и чей ход дальше */
        if (!side) { http_text(403, "Forbidden", "text/plain", "not a player\n"); return; }
        if (r->turn != side - 1) { http_text(409, "Conflict", "text/plain", "not your turn\n"); return; }
        form(q, "board", v, sizeof v);
        if (slen(v) != slen(r->board)) { http_text(400, "Bad", "text/plain", "bad board\n"); return; }
        scpy(r->board, v, 70); r->turn ^= 1; r->ver++;
        http_text(200, "OK", "text/plain", "ok\n");
        return;
    }
    if (!sncmp(path, "/api/new", 9)) {                     /* новая партия (любой из игроков) */
        if (!side) { http_text(403, "Forbidden", "text/plain", "not a player\n"); return; }
        scpy(r->board, start_board(r->game), 70); r->turn = 0; r->ver++;
        http_text(200, "OK", "text/plain", "ok\n");
        return;
    }
    if (!sncmp(path, "/api/leave", 11)) {
        if (side) { r->p[side - 1][0] = 0; r->key[side - 1] = 0; r->ver++; }
        http_text(200, "OK", "text/plain", "ok\n");
        return;
    }
    /* /api/state: "ВЕРСИЯ|ИГРА|ЧЕЙ ХОД|ИГРОК1|ИГРОК2|ДОСКА" */
    fmt(out, sizeof out, "%d|%s|%d|%s|%s|%s", r->ver, r->game, r->turn, r->p[0], r->p[1], r->board);
    http_text(200, "OK", "text/plain; charset=utf-8", out);
}

static const char PAGE1[] =
"<!doctype html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>Runix</title><style>"
"body{font-family:sans-serif;background:#eef2f6;margin:0;color:#223}h1{font-size:20px;margin:0;padding:12px 16px;background:#2b5d9a;color:#fff}"
".w{max-width:520px;margin:0 auto;padding:12px}button,input,select{font-size:16px;padding:8px 10px;margin:3px;border-radius:6px;border:1px solid #9ab}"
"button{background:#2b7de9;color:#fff;border:0}.g{display:grid;gap:3px;margin:10px auto;touch-action:manipulation}.c{background:#fff;display:flex;align-items:center;justify-content:center;font-size:32px;aspect-ratio:1;border-radius:4px;cursor:pointer;user-select:none}"
".d{background:#8a6a4a}.l{background:#e9d8b8}.s{outline:3px solid #f2b705;outline-offset:-3px}#st{margin:8px 0;font-weight:bold}.r{background:#fff;padding:8px;border-radius:6px;margin:4px 0;cursor:pointer}"
"</style></head><body><h1>";
static const char PAGE2[] =
"</h1><div class=w id=app></div><script>\n"
"var R,G,S=0,K=0,V=-1,B='',TU=0,P=['',''],sel=-1,app=document.getElementById('app');\n"
"function q(u,f){var x=new XMLHttpRequest();x.open(u.indexOf('/api/state')==0||u.indexOf('/api/rooms')==0?'GET':'POST',u);x.onload=function(){f&&f(x.status,x.responseText)};x.send()}\n"
"var NM={ttt:L.ttt,c4:L.c4,chk:L.chk,chess:L.chess};\n"
"function home(){app.innerHTML='<p>'+L.name+' <input id=nm value=\"'+(localStorage.rxn||'')+'\"></p><p>'+L.room+' <input id=rn value=\"'+L.def+'\"> <select id=gm><option value=ttt>'+L.ttt+'<option value=c4>'+L.c4+'<option value=chk>'+L.chk+'<option value=chess>'+L.chess+'</select> <button onclick=go()>'+L.play+'</button></p><h3>'+L.rooms+'</h3><div id=rl></div>';\n"
" q('/api/rooms',function(s,t){var h='';t.split('\\n').forEach(function(l){if(!l)return;var a=l.split('|');h+='<div class=r onclick=\"rn.value=\\''+a[0]+'\\';go()\">'+a[0]+' — '+NM[a[1]]+' ('+(a[2]||'?')+' / '+(a[3]||'?')+')</div>'});document.getElementById('rl').innerHTML=h||L.none})}\n"
"function go(){var n=nm.value||'?';localStorage.rxn=n;R=rn.value;q('/api/join?room='+encodeURIComponent(R)+'&game='+gm.value+'&name='+encodeURIComponent(n),function(s,t){if(s!=200)return;var a=t.split('|');S=+a[0];K=a[1];G=a[2];V=-1;poll()})}\n"
"function U(a){return a+'?room='+encodeURIComponent(R)+'&key='+K}\n"
"function poll(){if(!R)return;q(U('/api/state'),function(s,t){if(s==200){var a=t.split('|');if(+a[0]!=V){V=+a[0];G=a[1];TU=+a[2];P=[a[3],a[4]];B=a[5];draw()}}setTimeout(poll,1000)})}\n"
"function win(){var b=B,i,j,L4=[[0,1,2],[3,4,5],[6,7,8],[0,3,6],[1,4,7],[2,5,8],[0,4,8],[2,4,6]];\n"
" if(G=='ttt'){for(i=0;i<8;i++){var l=L4[i];if(b[l[0]]!='.'&&b[l[0]]==b[l[1]]&&b[l[1]]==b[l[2]])return b[l[0]]=='X'?1:2}return b.indexOf('.')<0?3:0}\n"
" if(G=='c4'){var d=[[1,0],[0,1],[1,1],[1,-1]];for(i=0;i<42;i++){var c=b[i];if(c=='.')continue;var x=i%7,y=i/7|0;for(j=0;j<4;j++){var k,ok=1;for(k=1;k<4;k++){var xx=x+d[j][0]*k,yy=y+d[j][1]*k;if(xx<0||xx>6||yy<0||yy>5||b[yy*7+xx]!=c){ok=0;break}}if(ok)return +c}}return b.indexOf('.')<0?3:0}\n"
" if(G=='chk'){var w=/[wW]/.test(b),k2=/[bB]/.test(b);return !w?2:!k2?1:0}\n"
" return b.indexOf('K')<0?2:b.indexOf('k')<0?1:0}\n"
"var PC={K:'♔',Q:'♕',R:'♖',B:'♗',N:'♘',P:'♙',k:'♚',q:'♛',r:'♜',b:'♝',n:'♞',p:'♟',w:'⛀',W:'⛁',x:'⛂',X:'⛃'};\n"
"function mine(c){if(G=='chk')return S==1?/[wW]/.test(c):/[bB]/.test(c);return S==1?/[A-Z]/.test(c):/[a-z]/.test(c)}\n"
"function draw(){var n=G=='c4'?7:G=='ttt'?3:8,h='<div><b>'+NM[G]+'</b> · '+L.room+' '+R+' <button onclick=\"leave()\">'+L.out+'</button></div><div>'+(G=='ttt'?'X':G=='c4'?'🔴':L.white)+': '+(P[0]||'…')+' &nbsp; '+(G=='ttt'?'O':G=='c4'?'🟡':L.black)+': '+(P[1]||'…')+'</div>';\n"
" var W=win(),st=W==3?L.draw:W?(P[W-1]||'?')+' '+L.won:!S?L.watch:TU==S-1?L.you:L.wait;h+='<div id=st>'+st+'</div><div class=g style=\"grid-template-columns:repeat('+n+',1fr)\">';\n"
" for(var i=0;i<B.length;i++){var c=B[i],x=i%n,y=i/n|0,cl='c',t='';\n"
"  if(G=='ttt')t=c=='.'?'':c;else if(G=='c4'){t=c=='1'?'🔴':c=='2'?'🟡':'';cl+=' l'}else{cl+=(x+y)%2?' d':' l';t=c=='.'?'':G=='chk'?{w:'⚪',W:'👑',b:'⚫',B:'♛'}[c]:PC[c]}\n"
"  if(i==sel)cl+=' s';h+='<div class=\"'+cl+'\" onclick=\"tap('+i+')\">'+t+'</div>'}\n"
" h+='</div>'+(S?'<button onclick=\"q(U(\\'/api/new\\'))\">'+L.again+'</button>':'');app.innerHTML=h}\n"
"function send(nb){B=nb;sel=-1;TU=1-TU;draw();q(U('/api/move')+'&board='+encodeURIComponent(nb))}\n"
"function tap(i){if(!S||TU!=S-1||win())return;var b=B.split(''),me=S==1;\n"
" if(G=='ttt'){if(b[i]!='.')return;b[i]=me?'X':'O';return send(b.join(''))}\n"
" if(G=='c4'){var x=i%7;for(var y=5;y>=0;y--)if(b[y*7+x]=='.'){b[y*7+x]=me?'1':'2';return send(b.join(''))}return}\n"
" if(sel<0||mine(b[i])){if(mine(b[i])){sel=i;draw()}return}\n"
" var f=sel,c=b[f];b[i]=c;b[f]='.';var fx=f%8,fy=f/8|0,tx=i%8,ty=i/8|0;\n"
" if(G=='chk'){if(Math.abs(tx-fx)>=2&&Math.abs(tx-fx)==Math.abs(ty-fy)){var dx=tx>fx?1:-1,dy=ty>fy?1:-1;for(var k=1;k<Math.abs(tx-fx);k++)b[(fy+dy*k)*8+fx+dx*k]='.'}if(c=='w'&&ty==0)b[i]='W';if(c=='b'&&ty==7)b[i]='B'}\n"
" else{if(c=='P'&&ty==0)b[i]='Q';if(c=='p'&&ty==7)b[i]='q'}\n"
" send(b.join(''))}\n"
"function leave(){q(U('/api/leave'));R=0;S=0;home()}\n"
"home();</script></body></html>";

static void page(void)
{
    static char lj[1400];
    int k = fmt(lj, sizeof lj, "<script>var L={name:'%s',room:'%s',def:'%s',play:'%s',rooms:'%s',none:'%s',ttt:'%s',c4:'%s',chk:'%s',chess:'%s',",
        T("Ваше имя:", "Your name:"), T("Комната", "Room"), T("дома", "home"), T("Играть", "Play"), T("Комнаты сейчас", "Rooms now"),
        T("пока никого — создайте свою", "nobody yet - create one"), T("Крестики-нолики", "Tic-tac-toe"), T("4 в ряд", "Four in a row"),
        T("Шашки", "Checkers"), T("Шахматы", "Chess"));
    fmt(lj + k, sizeof lj - k, "out:'%s',white:'%s',black:'%s',draw:'%s',won:'%s',watch:'%s',you:'%s',wait:'%s',again:'%s'}</script>",
        T("Выйти", "Leave"), T("Белые", "White"), T("Чёрные", "Black"), T("Ничья!", "Draw!"), T("победил(а)!", "wins!"),
        T("Вы смотрите", "You are watching"), T("Ваш ход", "Your move"), T("Ход соперника...", "Waiting for the opponent..."), T("Новая партия", "New game"));
    const char *u1 = lj, *t = T("Игры Runix", "Runix games");   /* строки пакета — уже UTF-8 */
    http_head(200, "OK", "text/html; charset=utf-8", slen(PAGE1) + slen(t) + slen(PAGE2) + slen(u1), 0);
    send_s(PAGE1); send_s(t); send_s(u1); send_s(PAGE2);
}

int main(const char *args)
{
    (void)args;
    char ip[20], info[200];
    my_addr(ip);
    if (!net_my_ip()) { net_listen(PORT, 10); my_addr(ip); }
    fmt(info, sizeof info, "%s  http://%s:%d/", T("Открыть в браузере:", "Open in a browser:"), ip, PORT);
    status_draw(T("Игровой сервер", "Game server"), info);
    for (;;) {
        if (want_stop()) break;
        if (net_listen(PORT, 300)) {
            req_n = recv_head(req, sizeof req, &body_at, 4000);
            if (req_n > 0) {
                char method[16], path[300];
                req_line(req, method, path, sizeof path);
                served++;
                if (!sncmp(path, "/api/", 5)) api(path, query(req));
                else if (!sncmp(path, "/", 2)) page();
                else http_text(404, "Not Found", "text/plain", "no\n");
            }
            net_close();
        } else sleep_ms(30);
    }
    return 0;
}
