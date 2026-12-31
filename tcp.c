/* ============================================================
   tcp.c — TCP (маленький) и HTTP / HTTPS.

   TCP — надёжная "трубка" между двумя программами в сети:
   каждый байт пронумерован, получатель подтверждает (ACK),
   что получил, — потерянное отправят снова. Соединение
   начинается "рукопожатием" из трёх шагов:
       мы:  SYN        "давай поговорим, мой номер — X"
       они: SYN+ACK    "давай, мой номер — Y, жду X+1"
       мы:  ACK        "жду Y+1"
   и заканчивается обменом FIN ("я всё").

   Пришедшие байты складываем в кольцевой буфер, а читают их
   tcp_read — понемногу, сколько нужно (это важно для HTTPS:
   там сначала идёт обмен ключами, а потом уже страница).

   HTTP — язык веба: отправляем текст
       GET /index.txt HTTP/1.0
   и получаем "HTTP/1.0 200 OK", заголовки, пустую строку и
   сам файл. HTTPS — то же самое, но внутри шифрованного
   канала TLS (tls.c).
   ============================================================ */
#include "runix.h"

#define FIN 0x01
#define SYN 0x02
#define RST 0x04
#define PSH 0x08
#define ACK 0x10
#define SLOT_SIZE 65536         /* память соединения */
#define TX_SIZE 16384           /* (4.5) отправленное, но ещё не подтверждённое: потеряется — пошлём снова */
#define RX_SIZE (SLOT_SIZE - TX_SIZE)   /* кольцевой буфер приёма */
#define MSS 1400                /* самый большой кусок, который отправляем */

struct tcp_hdr { u16 sport, dport; u32 seq, ack; u16 off_flags, window, csum, urg; } __attribute__((packed));

static u16 htons(u16 v) { return (v >> 8) | (v << 8); }
static u32 rnd32(void) { u32 v; net_random((u8 *)&v, 4); return v; }
static u32 htonl(u32 v) { return (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24); }

enum { CLOSED, SYN_SENT, OPEN, LISTEN, SYN_RCVD };
/* (4.3) соединения — как в Linux: у КАЖДОЙ задачи своё (веб-сервер, облако, календарь... слушают
   свои порты одновременно, никто никого не ждёт). Буферы приёма — по 64 КБ в свободной памяти
   124..126 МБ (TCP_RX_MEM). Если памяти меньше 128 МБ: большой буфер rx_main (16 КБ) — тому, кто
   начинает соединение, пока он свободен; остальным — по 512 байт (медленнее, но работает).
   Ещё есть "боковое" соединение для WebSocket браузера: его память даёт модуль JavaScript. */
struct tcb {
    int state, peer_closed, reset;
    u32 remote_ip, snd_nxt, rcv_nxt;
    u16 local_port, remote_port, alt;   /* alt — второй порт, который слушаем (443 рядом с 80) */
    u16 lport, lalt;                    /* (4.3) порты службы: помним и между гостями */
    u8 *rx;
    u32 rx_size, rx_in, rx_out;         /* сколько всего положили / забрали */
    /* (4.5) отправка: байты от una (что подтвердили) до snd_nxt лежат в кольце tx, пока их не подтвердят */
    u8 *tx;
    u32 tx_size, tx_off, tx_len, una, peer_win;
    u32 rt_t, rto, ok_t, rec;           /* когда слали последний раз, через сколько повторить, когда последний раз был успех, до какого номера догоняем */
    int dup, kick, direct, fresh;       /* fresh — гость дозвонился, но служба о нём ещё не знает; */ /* повторы ACK; "послать сразу"; direct — задача + 1: мало памяти, шлём прямо из её данных */
};
#define RX_LOW 16384
#define RX_SMALL 512
static u8 rx_main[RX_LOW], rx_small[16][RX_SMALL];
static struct tcb *rx_owner;            /* у кого rx_main (мало памяти) */
static int tcbs_own;
#define TCP_RX_MEM HI_TASK_MEM           /* 124 МБ: 32 x 64 КБ (больше никем не занято) */
static struct tcb tcbs[TASK_MAX];
static int tcbs_ready;
static struct tcb *tside;
static struct tcb taux;                 /* (4.3) второе соединение задачи aux_task (прокси веб-сервера) */
static int aux_task = -1;
static int side_task = -1, side_on;
static volatile int busy;               /* замок: общие вещи (шифрование TLS, загрузки по HTTP) — по очереди */
static int busy_task = -1;
/* звонок на порт, чья служба сейчас занята другим гостем, — запомнить (до 20 с), ответить, когда освободится */
#define PEND_N 64                       /* (4.7) было 16 */
#define PEND_T (20 * TIMER_HZ)
static struct { u32 ip, seq, t; u16 sport, dport; } pend[PEND_N];
static void tcbs_init(void)
{
    if (tcbs_ready) return;
    int own = 1024 + BOOT_MEM_KB >= 128 * 1024;
    for (int i = 0; i < TASK_MAX; i++) {
        tcbs[i].rx = own ? (u8 *)(TCP_RX_MEM + i * SLOT_SIZE) : rx_small[i & 15];
        tcbs[i].rx_size = own ? RX_SIZE : RX_SMALL;
        if (own) { tcbs[i].tx = tcbs[i].rx + RX_SIZE; tcbs[i].tx_size = TX_SIZE; }
        tcbs[i].local_port = 40000;
    }
    tcbs_own = own;
    tcbs_ready = 1;
}
static void rx_pick(struct tcb *T)             /* мало памяти: новое соединение — взять большой буфер, если свободен */
{
    if (tcbs_own || T == tside) return;
    int i = T - tcbs;
    if (rx_owner && rx_owner != T && rx_owner->state != CLOSED && rx_owner->state != LISTEN && task_alive(rx_owner - tcbs)) { T->rx = rx_small[i & 15]; T->rx_size = RX_SMALL; return; }
    if (rx_owner && rx_owner != T) { rx_owner->rx = rx_small[(rx_owner - tcbs) & 15]; rx_owner->rx_size = RX_SMALL; }
    rx_owner = T; T->rx = rx_main; T->rx_size = RX_LOW;
}
int tcp_side_now(void) { return side_on && tside && task_current() == side_task; }
static struct tcb *TC(void)
{
    if (tcp_side_now()) return tside;
    tcbs_init();
    if (aux_task >= 0 && aux_task == task_current()) return &taux;
    int t = task_current();
    return &tcbs[t >= 0 && t < TASK_MAX ? t : 0];
}
int tcp_side_mem(void *mem, int size)   /* память для бокового соединения (>= 4 КБ) */
{
    if (size < (int)sizeof(struct tcb) + 4096) return 0;
    struct tcb *t = mem;
    memset(t, 0, sizeof(*t));
    t->rx = (u8 *)mem + sizeof(*t);
    t->rx_size = size - sizeof(*t);
    if (t->rx_size >= 16384) { t->tx_size = 4096; t->rx_size -= t->tx_size; t->tx = t->rx + t->rx_size; }
    tside = t;
    return 1;
}
void tcp_side(int on) { side_task = task_current(); side_on = on; }
void tcp_aux(int on)
{
    tcbs_init();
    if (!taux.rx) { taux.rx = tcbs_own ? (u8 *)(HI_TASK_MEM + 0x320000) : rx_small[15]; taux.rx_size = tcbs_own ? RX_SIZE : RX_SMALL; if (tcbs_own) { taux.tx = taux.rx + RX_SIZE; taux.tx_size = TX_SIZE; } }
    aux_task = on ? task_current() : -1;
}   /* дальше tcp_* и tls_* этой задачи — про боковое */
int tcp_avail(void) { net_poll(); struct tcb *T = TC(); return T->rx_in - T->rx_out; }

static void tcb_fresh(struct tcb *T)           /* новое соединение: всё с нуля */
{
    T->rx_in = T->rx_out = 0;
    T->reset = T->peer_closed = 0;
    T->tx_off = T->tx_len = 0; T->dup = T->kick = 0;
    if (T->direct) { T->direct = 0; T->tx = 0; T->tx_size = 0; }
    T->peer_win = MSS; T->rto = TIMER_HZ / 2;
    T->ok_t = T->rt_t = timer_ticks();
}
static u32 rx_free(struct tcb *T) { return T->rx_size - (T->rx_in - T->rx_out); }

/* Контрольная сумма TCP считается вместе с "псевдозаголовком":
   адреса отправителя и получателя, протокол и длина */
static u16 tcp_checksum(u32 src, u32 dst, const u8 *seg, int len)
{
    u32 sum = 0;
    const u8 *s = (const u8 *)&src, *d = (const u8 *)&dst;
    sum += (s[0] << 8 | s[1]) + (s[2] << 8 | s[3]) + (d[0] << 8 | d[1]) + (d[2] << 8 | d[3]);
    sum += 6 + len;
    for (int i = 0; i + 1 < len; i += 2) sum += (seg[i] << 8) | seg[i + 1];
    if (len & 1) sum += seg[len - 1] << 8;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return htons(~sum & 0xFFFF);
}

/* (4.5) сумма пришедшего пакета верна? Виртуальные карты иногда отдают пакет, где посчитана только сумма
   псевдозаголовка (остальное доделала бы настоящая карта) — это тоже годится */
int tcp_sum_ok(u32 src, u32 dst, const u8 *seg, int len)
{
    if (len < 20) return 0;
    if (!tcp_checksum(src, dst, seg, len)) return 1;
    const u8 *s = (const u8 *)&src, *d = (const u8 *)&dst;
    u32 p = (s[0] << 8 | s[1]) + (s[2] << 8 | s[3]) + (d[0] << 8 | d[1]) + (d[2] << 8 | d[3]) + 6, q = p + len, c = seg[16] << 8 | seg[17];
    while (p >> 16) p = (p & 0xFFFF) + (p >> 16);
    while (q >> 16) q = (q & 0xFFFF) + (q >> 16);
    return c == p || c == q;
}

static void tcp_xmit(struct tcb *T, u8 flags, u32 seq, const void *data, int len)   /* отправить сегмент (номера не двигает) */
{
    u8 seg[MSS + 64];                           /* (4.3) свой у каждого вызова: отправляют несколько задач сразу */
    struct tcp_hdr *h = (struct tcp_hdr *)seg;
    int hl = sizeof(*h);
    if (len > MSS) len = MSS;
    if (flags & SYN) {                          /* параметр MSS: "присылай куски до 1460 байт" */
        seg[hl] = 2; seg[hl + 1] = 4; seg[hl + 2] = 1460 >> 8; seg[hl + 3] = 1460 & 0xFF;
        hl += 4;
    }
    u32 win = rx_free(T);
    if (win > 32768) win = 32768;
    h->sport = htons(T->local_port); h->dport = htons(T->remote_port);
    h->seq = htonl(seq); h->ack = htonl(T->rcv_nxt);
    h->off_flags = htons(((hl / 4) << 12) | flags);
    h->window = htons(win); h->csum = 0; h->urg = 0;
    if (len) memcpy(seg + hl, data, len);
    h->csum = tcp_checksum(net_my_ip(), T->remote_ip, seg, hl + len);
    net_send_ip(T->remote_ip, 6, seg, hl + len);
}
static void tcp_send(struct tcb *T, u8 flags)   /* служебный сегмент без данных; SYN и FIN занимают один номер */
{
    u32 seq = T->snd_nxt;
    if (flags & (SYN | FIN)) T->snd_nxt++;      /* сначала номер, потом отправка: ответ "самому себе" приходит ещё внутри неё */
    tcp_xmit(T, flags, seq, 0, 0);
}
static void tcp_resend(struct tcb *T)           /* (4.5) первый неподтверждённый кусок — ещё раз */
{
    u8 b[MSS];
    irq_off();
    u32 n = T->tx_len < MSS ? T->tx_len : MSS, seq = T->una;
    for (u32 i = 0; i < n; i++) b[i] = T->tx[(T->tx_off + i) % T->tx_size];
    T->rt_t = timer_ticks();
    irq_on();
    if (n) tcp_xmit(T, PSH | ACK, seq, b, n);
}
/* (4.5) зовёт net_poll: у кого пора повторить потерянное; недоделанное рукопожатие не держит порт вечно */
static void tick1(struct tcb *T)
{
    u32 now = timer_ticks();
    if (T->state == SYN_RCVD) {
        if (now - T->ok_t > 4 * TIMER_HZ) { T->state = LISTEN; T->remote_ip = 0; T->local_port = T->lport ? T->lport : T->local_port; }
        else if (now - T->rt_t > TIMER_HZ) { T->rt_t = now; tcp_xmit(T, SYN | ACK, T->snd_nxt - 1, 0, 0); }
        return;
    }
    if (T->state != OPEN || T->reset || !T->tx_len || !T->tx) return;
    if (T->direct && T->direct != task_current() + 1) return;   /* её данные видны только ей самой */
    if (now - T->ok_t > 12 * TIMER_HZ) { T->reset = 1; T->peer_closed = 1; return; }   /* 12 секунд ни одного подтверждения — связи нет */
    if (!T->kick && now - T->rt_t < T->rto) return;
    if (!T->kick) { T->rto = T->rto * 2 > 2 * TIMER_HZ ? 2 * TIMER_HZ : T->rto * 2; T->rec = T->snd_nxt; }
    T->kick = 0;
    tcp_resend(T);
}
#ifdef __x86_64__
/* (4.6) соединения больших программ Linux: их много, и ни одно не ждёт (ext2/lxbig.c).
   Память даёт программа: по 64 КБ буферов на каждое */
#define XT_MAX 48
struct xtcb { struct tcb t; u8 used, closing, tries; u32 gen; };
static struct xtcb xt[XT_MAX];
static u8 *xt_mem;
u32 tcp_x_mem(u8 *mem) { xt_mem = 0; for (int i = 0; i < XT_MAX; i++) { if (xt[i].used && xt[i].t.state == OPEN && !xt[i].t.reset) tcp_send(&xt[i].t, RST | ACK); memset(&xt[i], 0, sizeof(xt[i])); } xt_mem = mem; return XT_MAX * SLOT_SIZE; }
static void xt_tick(struct xtcb *x)
{
    struct tcb *T = &x->t;
    if (!x->used) return;
    if (T->state == SYN_SENT && !T->reset && timer_ticks() - T->rt_t > TIMER_HZ) {
        if (++x->tries > 6) { T->reset = 2; T->peer_closed = 1; x->gen++; }
        else { T->rt_t = timer_ticks(); tcp_xmit(T, SYN, T->snd_nxt - 1, 0, 0); }
        return;
    }
    int r = T->reset;
    tick1(T);
    if (r != T->reset) x->gen++;
    if (x->closing && (!T->tx_len || T->state != OPEN || T->reset)) {
        if (T->state == OPEN && !T->reset) tcp_send(T, FIN | ACK);
        T->state = CLOSED; x->used = 0;
    }
}
#endif
void tcp_tick(void)
{
    if (!tcbs_ready) return;
#ifdef __x86_64__
    if (xt_mem) for (int i = 0; i < XT_MAX; i++) xt_tick(&xt[i]);
#endif
    for (int i = 0; i < TASK_MAX; i++) tick1(&tcbs[i]);
    if (tside) tick1(tside);
    tick1(&taux);
}
static void acked(struct tcb *T, u32 ack, u32 win, int dlen)   /* собеседник подтвердил всё до ack */
{
    irq_off();
    u32 n = ack - T->una;
    if ((i32)n > 0) {
        u32 k = n < T->tx_len ? n : T->tx_len;
        if (T->tx_size) T->tx_off = (T->tx_off + k) % T->tx_size;
        T->tx_len -= k;
        T->una = ack; T->dup = 0;
        T->ok_t = T->rt_t = timer_ticks(); T->rto = TIMER_HZ / 2;
        if (T->tx_len && (i32)(T->rec - ack) > 0) T->kick = 1;   /* догоняем после потери: следующий кусок — сразу */
    } else if (!n && T->tx_len && !dlen && win == T->peer_win && ++T->dup == 3) { T->rec = T->snd_nxt; T->kick = 1; }   /* три раза "жду тот же" — потерялся */
    if (!win) T->ok_t = timer_ticks() - (T->tx_len ? 0 : TIMER_HZ);   /* жив, просто занят (окно 0) */
    T->peer_win = win;
    irq_on();
}
static void send_rst(u32 src, struct tcp_hdr *h, int dlen, u8 flags)   /* "здесь никто не слушает" */
{
    struct tcb t; memset(&t, 0, sizeof(t));
    t.rx = 0; t.rx_size = 0;
    t.remote_ip = src; t.local_port = htons(h->dport); t.remote_port = htons(h->sport);
    if (flags & ACK) { t.snd_nxt = htonl(h->ack); tcp_send(&t, RST); }
    else { t.snd_nxt = 0; t.rcv_nxt = htonl(h->seq) + dlen + ((flags & SYN) ? 1 : 0); tcp_send(&t, RST | ACK); }
}
static void pend_add(u32 ip, u16 sport, u16 dport, u32 seq)
{
    u32 now = timer_ticks();
    int k = -1;
    for (int i = 0; i < PEND_N; i++) {              /* (4.7) очередь честная: повторный звонок места не теряет, новый старого не вытесняет */
        int old = !pend[i].t || now - pend[i].t > PEND_T;
        if (!old && pend[i].ip == ip && pend[i].sport == sport && pend[i].dport == dport) { pend[i].seq = seq; return; }
        if (old) k = i;
    }
    if (k < 0) return;                              /* мест нет: гость сам позвонит ещё раз */
    pend[k].ip = ip; pend[k].sport = sport; pend[k].dport = dport; pend[k].seq = seq; pend[k].t = now ? now : 1;
}
static void accept_syn(struct tcb *T, u32 src, u16 sport, u16 dport, u32 seq)
{
    T->local_port = dport;
    T->remote_ip = src; T->remote_port = sport;
    T->rcv_nxt = seq + 1;
    T->snd_nxt = rnd32();                  /* (4.5) по-настоящему случайный: угадать его чужому нельзя */
    rx_pick(T); tcb_fresh(T);
    T->state = SYN_RCVD; T->fresh = 1;
    tcp_send(T, SYN | ACK);                    /* "давай, мой номер — ..." */
}

/* Пришёл TCP-сегмент (вызывает net.c): найти, чьё это соединение */
void tcp_input(u32 src, u8 *seg, int len)
{
    struct tcp_hdr *h = (struct tcp_hdr *)seg;
    if (len < (int)sizeof(*h)) return;
    tcbs_init();
    u16 of = htons(h->off_flags);
    u8 flags = of & 0x3F;
    u16 dp = htons(h->dport), sp = htons(h->sport);
    int hl = (of >> 12) * 4;
    if (hl < 20 || hl > len) return;
    struct tcb *T = 0;
    if (tside && tside->state != CLOSED && tside->state != LISTEN && dp == tside->local_port && src == tside->remote_ip && sp == tside->remote_port) T = tside;
    if (!T && taux.state != CLOSED && taux.state != LISTEN && dp == taux.local_port && src == taux.remote_ip && sp == taux.remote_port) T = &taux;
#ifdef __x86_64__
    if (xt_mem) for (int i = 0; !T && i < XT_MAX; i++) {
        struct tcb *c = &xt[i].t;
        if (xt[i].used && c->state != CLOSED && c->local_port == dp && c->remote_ip == src && c->remote_port == sp) { T = c; xt[i].gen++; }
    }
#endif
    for (int i = 0; !T && i < TASK_MAX; i++) {
        struct tcb *c = &tcbs[i];
        if (c->state != CLOSED && c->state != LISTEN && c->local_port == dp && c->remote_ip == src && c->remote_port == sp) T = c;
    }
    if (!T) {
        if ((flags & (SYN | ACK | RST)) != SYN) { if (!(flags & RST)) send_rst(src, h, len - hl, flags); return; }
        for (int i = 0; i < TASK_MAX; i++) {          /* звонок: кто слушает этот порт? */
            struct tcb *c = &tcbs[i];
            if (c->state == LISTEN && (c->local_port == dp || (c->alt && c->alt == dp)) && task_alive(i)) {
                if (!fw_allow(src, dp)) return;       /* брандмауэр (firewall.c): этому адресу сюда нельзя */
                for (int k = 0; k < PEND_N; k++) if (pend[k].ip == src && pend[k].sport == sp) pend[k].t = 0;
                accept_syn(c, src, sp, dp, htonl(h->seq));
                return;
            }
        }
        for (int i = 0; i < TASK_MAX; i++) {          /* служба есть, но занята другим гостем — пусть подождёт */
            struct tcb *c = &tcbs[i];
            if (((c->state != CLOSED && c->remote_ip && (c->local_port == dp || (c->alt && c->alt == dp))) || (c->lport && (c->lport == dp || c->lalt == dp))) && task_alive(i)) {
                pend_add(src, sp, dp, htonl(h->seq));
                return;
            }
        }
        send_rst(src, h, 0, flags);                   /* порт закрыт: сразу сказать (а не молчать 20 секунд) */
        return;
    }
    u8 *data = seg + hl;
    int dlen = len - hl;
    u32 seq = htonl(h->seq), ack = htonl(h->ack), win = htons(h->window);
    /* (4.5) верим только тому, кто знает номера этого соединения: раньше хватало угадать порты, чтобы оборвать его или открыть за другого */
    if (T->state == SYN_RCVD) {
        if (flags & RST) { if (seq == T->rcv_nxt) { T->state = LISTEN; T->remote_ip = 0; T->local_port = T->lport ? T->lport : T->local_port; } return; }
        if ((flags & (SYN | ACK)) == SYN) { T->rt_t = timer_ticks(); tcp_xmit(T, SYN | ACK, T->snd_nxt - 1, 0, 0); return; }   /* SYN повторили: наш ответ потерялся */
        if (!(flags & ACK)) return;
        if (ack != T->snd_nxt) { send_rst(src, h, dlen, flags); return; }
        T->una = ack; T->rec = ack; T->peer_win = win; T->ok_t = timer_ticks();
        T->state = OPEN;                            /* рукопожатие закончено */
    }
    if (T->state == SYN_SENT) {
        if (!(flags & ACK) || ack != T->snd_nxt) { if ((flags & ACK) && !(flags & RST)) send_rst(src, h, dlen, flags); return; }
        if (flags & RST) { T->reset = 1; T->peer_closed = 1; return; }
        if (flags & SYN) {
            T->rcv_nxt = seq + 1;
            T->una = ack; T->rec = ack; T->peer_win = win; T->ok_t = timer_ticks();
            T->state = OPEN;
            tcp_send(T, ACK);                       /* третий шаг рукопожатия */
        }
        return;
    }
    if (flags & RST) {
        if (seq == T->rcv_nxt) { T->reset = 1; T->peer_closed = 1; }
        else if (seq - T->rcv_nxt < T->rx_size) tcp_send(T, ACK);   /* почти угадал: настоящий собеседник повторит с точным номером */
        return;
    }
    if (flags & SYN) { tcp_send(T, ACK); return; }
    if (!(flags & ACK)) return;
    if ((i32)(ack - T->snd_nxt) > 0) { tcp_send(T, ACK); return; }   /* подтверждает то, чего мы не посылали */
    acked(T, ack, win, dlen);
    u32 old = T->rcv_nxt - seq;
    if (dlen > 0 && (i32)old > 0 && old < (u32)dlen) { data += old; dlen -= old; seq += old; }   /* начало у нас уже есть */
    if (dlen > 0) {
        if (seq == T->rcv_nxt && !T->peer_closed && T->rx_size) {   /* ровно то, что ждали */
            u32 take = rx_free(T);
            if (take > (u32)dlen) take = dlen;
            for (u32 i = 0; i < take; i++) T->rx[(T->rx_in + i) % T->rx_size] = data[i];
            irq_off(); T->rx_in += take; irq_on();
            T->rcv_nxt += take;                    /* не влезло — пришлют ещё раз */
        }
        tcp_send(T, ACK);                          /* "получил до T->rcv_nxt" */
    }
    if ((flags & FIN) && seq + dlen == T->rcv_nxt && !T->peer_closed) {
        T->rcv_nxt++;
        T->peer_closed = 1;
        tcp_send(T, ACK);
    }
}

/* ---------------- соединение ---------------- */
/* Соединение, оставленное открытым после прошлого ответа (keep-alive): следующий
   запрос к тому же серверу пойдёт по нему — без нового соединения и шифрования.
   (4.3) Оно — у той задачи, что его открыла (ka_T) */
static int ka_open, ka_tls;
static u32 ka_ip;
static u16 ka_port;
static char ka_host[64];
static struct tcb *ka_T;
static void ka_drop(void)
{
    if (!ka_open) return;
    ka_open = 0;
    if (ka_T != TC()) { if (ka_T && ka_T->state == OPEN && !ka_T->reset && ka_T->remote_ip == ka_ip && ka_T->remote_port == ka_port) tcp_send(ka_T, RST | ACK); if (ka_T && ka_T->remote_ip == ka_ip && ka_T->remote_port == ka_port && ka_T->state == OPEN) ka_T->state = CLOSED; return; }   /* чужое: шифрование уже не продолжить */
    if (ka_tls) tls_close();
    tcp_close();
}

static int aux_auto;                    /* (4.3) запасное соединение взято само: служба с гостем запустила загрузку */
void tcp_aux_release(void)              /* (4.3) после SYS_SPAWN: служба снова со своим гостем */
{
    if (!aux_auto || aux_task != task_current()) return;
    if (taux.state == OPEN && !taux.reset) tcp_send(&taux, RST | ACK);
    taux.state = CLOSED; aux_auto = 0; aux_task = -1;
}
int tcp_connect(u32 ip, u16 port)
{
    struct tcb *T = TC();
    if (T != tside && T != &taux && T->lport && T->state != CLOSED && T->state != LISTEN) {   /* (4.3) у задачи гость (ssh, веб-консоль): его не трогаем */
        for (int w = 0; aux_task >= 0 && w < 500; w++) sleep_ms(20);
        if (aux_task < 0) { tcp_aux(1); aux_auto = 1; T = &taux; }
    }
    if (T != tside && T != &taux) ka_drop();                      /* новое соединение — старое закрыть */
    static u16 next_port;
    for (int k = 0, bad = 1; bad && k < 50; k++) {   /* (4.5) случайный, но не занятый другой задачей */
        next_port = 40000 + rnd32() % 20000; bad = 0;
        for (int i = 0; i < TASK_MAX; i++) if (tcbs[i].state != CLOSED && tcbs[i].local_port == next_port) bad = 1;
    }
    T->remote_ip = ip; T->remote_port = port;
    T->local_port = T == tside ? 60000 + rnd32() % 5000 : next_port;   /* (aux — тоже next_port) */
    T->snd_nxt = rnd32();                    /* начальный номер — случайный */
    rx_pick(T); tcb_fresh(T);
    T->alt = 0;
    T->state = SYN_SENT;
    for (int attempt = 0; attempt < 3 && T->state != OPEN; attempt++) {
        tcp_send(T, SYN);
        u32 end = timer_ticks() + TIMER_HZ;
        while (T->state == SYN_SENT && !T->reset && timer_ticks() < end) { net_poll(); sleep_ms(10); }
        if (T->state != OPEN) T->snd_nxt--;           /* SYN не дошёл — пробуем тот же номер */
        if (T->reset) break;                          /* (4.5) "порт закрыт" — ждать нечего */
    }
    if (T->state != OPEN) { T->state = CLOSED; if (aux_auto && T == &taux) { aux_auto = 0; aux_task = -1; } return 0; }
    return 1;
}

#ifdef __x86_64__
int tcp_x_open(u32 ip, u16 port)                /* начать соединение; номер или -1 */
{
    tcbs_init();
    irq_off();
    int i = 0;
    while (i < XT_MAX && xt[i].used) i++;
    if (i == XT_MAX || !xt_mem) { irq_on(); return -1; }
    memset(&xt[i], 0, sizeof(xt[i]));
    xt[i].used = 1;
    irq_on();
    struct tcb *T = &xt[i].t;
    for (int k = 0, bad = 1; bad && k < 50; k++) {
        T->local_port = 20000 + rnd32() % 20000; bad = 0;
        for (int j = 0; j < XT_MAX; j++) if (j != i && xt[j].used && xt[j].t.local_port == T->local_port) bad = 1;
    }
    T->rx = xt_mem + i * SLOT_SIZE; T->rx_size = RX_SIZE; T->tx = T->rx + RX_SIZE; T->tx_size = TX_SIZE;
    T->remote_ip = ip; T->remote_port = port; T->snd_nxt = rnd32();
    tcb_fresh(T);
    T->state = SYN_SENT;
    tcp_send(T, SYN);
    return i;
}
/* 0 — соединяется, 1 — открыто, -1 — отказ, -2 — не дождались, -3 — оборвано */
int tcp_x_state(int i) { struct tcb *T = &xt[i].t; return T->reset ? (T->state == SYN_SENT ? (T->reset == 2 ? -2 : -1) : -3) : T->state == SYN_SENT ? 0 : 1; }
int tcp_x_avail(int i) { return xt[i].t.rx_in - xt[i].t.rx_out; }
int tcp_x_eof(int i) { return xt[i].t.peer_closed; }
u32 tcp_x_gen(int i) { return xt[i].gen; }
u16 tcp_x_port(int i) { return xt[i].t.local_port; }
int tcp_x_room(int i) { struct tcb *T = &xt[i].t; u32 lim = T->peer_win < T->tx_size ? T->peer_win : T->tx_size; if (T->state != OPEN || T->reset) return 0; if (!T->peer_win && !T->tx_len && timer_ticks() - T->rt_t > TIMER_HZ / 2) return 1; return lim > T->tx_len ? lim - T->tx_len : 0; }
int tcp_x_read(int i, u8 *buf, int max, int peek)
{
    struct tcb *T = &xt[i].t;
    int have = T->rx_in - T->rx_out, n = have < max ? have : max, low = rx_free(T) < RX_SIZE / 2;
    if (n <= 0) return 0;
    u32 a = T->rx_out % T->rx_size, k = T->rx_size - a;
    if (k > (u32)n) k = n;
    memcpy(buf, T->rx + a, k); memcpy(buf + k, T->rx, n - k);
    if (peek) return n;
    irq_off();
    T->rx_out += n;
    if (T->rx_out >= T->rx_size) { T->rx_out -= T->rx_size; T->rx_in -= T->rx_size; }
    irq_on();
    if (low && T->state == OPEN && !T->peer_closed) tcp_send(T, ACK);   /* "место освободилось" */
    return n;
}
int tcp_x_write(int i, const u8 *d, int len)    /* сколько взяли */
{
    struct tcb *T = &xt[i].t;
    int done = 0;
    while (done < len) {
        int n = tcp_x_room(i);
        if (n > len - done) n = len - done;
        if (n > MSS) n = MSS;
        if (n <= 0) break;
        irq_off();
        u32 at = T->tx_off + T->tx_len;
        for (int k = 0; k < n; k++) T->tx[(at + k) % T->tx_size] = d[done + k];
        if (!T->tx_len) T->rt_t = T->ok_t = timer_ticks();
        T->tx_len += n;
        u32 seq = T->snd_nxt;
        T->snd_nxt += n;
        irq_on();
        tcp_xmit(T, PSH | ACK, seq, d + done, n);
        done += n;
    }
    return done;
}
void tcp_x_close(int i) { xt[i].closing = 1; if (xt[i].t.state == SYN_SENT) { xt[i].t.state = CLOSED; xt[i].used = 0; } net_poll(); }
#endif

static void wait_net(u32 t0)                    /* подождать пакет: первый тик — не засыпая (ответ обычно приходит сразу) */
{
    net_poll();
    if (timer_ticks() - t0 > 1) sleep_ms(1);
}
/* (4.5) Не больше, чем собеседник готов принять, и каждый кусок помним, пока он не подтвердит.
   Раньше всё уходило сразу и один раз: потерялся пакет — файл приходил битым или обрывался */
static int write_part(struct tcb *T, const u8 *d, int len)
{
    u32 t0 = timer_ticks();
    while (len > 0) {
        if (T->state != OPEN || T->reset) return 0;
        u32 lim = T->peer_win < T->tx_size ? T->peer_win : T->tx_size;
        u32 room = lim > T->tx_len ? lim - T->tx_len : 0, want = len < MSS ? len : MSS;
        if (want > T->tx_size / 2) want = T->tx_size / 2 + 1;
        if (!T->peer_win && !T->tx_len && timer_ticks() - t0 > TIMER_HZ / 2) room = 1;   /* окно закрыто: пробуем одним байтом */
        else if (room < want && !(room && !T->tx_len)) { wait_net(t0); continue; }
        u32 n = room < (u32)len ? room : (u32)len;
        if (n > MSS) n = MSS;
        irq_off();
        u32 at = T->tx_off + T->tx_len;
        if (!T->direct) for (u32 i = 0; i < n; i++) T->tx[(at + i) % T->tx_size] = d[i];
        if (!T->tx_len) T->rt_t = T->ok_t = timer_ticks();
        T->tx_len += n;
        u32 seq = T->snd_nxt;
        T->snd_nxt += n;
        irq_on();
        tcp_xmit(T, PSH | ACK, seq, d, n);
        d += n; len -= n;
        net_poll();
        t0 = timer_ticks();
    }
    return 1;
}
static int drain(struct tcb *T, u32 ticks)      /* дождаться, пока всё подтвердят (не дольше ticks без успеха) */
{
    u32 t0 = timer_ticks();
    while (T->tx_len && T->state == OPEN && !T->reset && timer_ticks() - T->ok_t < ticks) wait_net(t0);
    return !T->tx_len;
}
int tcp_write(const void *data, int len)
{
    struct tcb *T = TC();
    const u8 *d = data;
    if (T->tx && !T->direct) return len <= 0 || write_part(T, d, len);
    while (len > 0) {                           /* своего буфера нет (мало памяти): по 8 КБ прямо из данных, каждый раз ждём ответа */
        int n = len < 8192 ? len : 8192;
        T->direct = task_current() + 1; T->tx = (u8 *)d; T->tx_size = n; T->tx_off = T->tx_len = 0;
        int ok = write_part(T, d, n) && drain(T, 12 * TIMER_HZ);
        T->tx_len = 0; T->tx = 0; T->tx_size = 0; T->direct = 0;
        if (!ok) { T->reset = 1; return 0; }
        d += n; len -= n;
    }
    return 1;
}

/* Прочитать до max байт. >0 — сколько прочитали, 0 — за timeout_ms
   ничего не пришло, -1 — соединение закрыто и всё прочитано */
int tcp_read(u8 *buf, int max, int timeout_ms)
{
    struct tcb *T = TC();
    u32 end = timer_ticks() + timeout_ms / (1000 / TIMER_HZ) + 1;
    for (;;) {
        net_poll();
        u32 have = T->rx_in - T->rx_out;
        if (have) {
            int n = have < (u32)max ? (int)have : max;
            int was_full = rx_free(T) < 4096;
            for (int i = 0; i < n; i++) buf[i] = T->rx[(T->rx_out + i) % T->rx_size];
            irq_off();
            T->rx_out += n;
            if (T->rx_out >= T->rx_size) { T->rx_out -= T->rx_size; T->rx_in -= T->rx_size; }   /* (4.5) счётчики не растут без конца: 48 КБ — не степень двойки */
            irq_on();
            if (was_full && T->state == OPEN) tcp_send(T, ACK);   /* "место освободилось" */
            return n;
        }
        if (T->peer_closed || T->state != OPEN) return -1;
        if (timer_ticks() >= end) return 0;
        sleep_ms(10);
    }
}

u16 tcp_port_now(void) { return TC()->local_port; }
u32 tcp_peer_ip(void) { struct tcb *T = TC(); return T->state == OPEN || T->state == SYN_RCVD ? T->remote_ip : 0; }
/* (4.3) ждать сразу на двух портах (80 и 443): ответ — номер порта, 0 — никто */
int tcp_accept2(u16 port, u16 alt, int timeout_ms)
{
    struct tcb *T = TC();
    T->alt = alt;
    int r = tcp_accept(port, timeout_ms);
    return r ? T->local_port : 0;
}
/* Сервер: ждать входящее соединение на порт port. 1 — кто-то подключился.
   (4.3) Слушает дальше и между вызовами (LISTEN остаётся): звонок не теряется */
int tcp_accept(u16 port, int timeout_ms)
{
    struct tcb *T = TC();
    if (T->lport && port != T->lport && port != T->lalt && (T->state == OPEN || T->state == SYN_RCVD)) {   /* (4.3) у задачи гость (ssh): чужой порт не слушаем */
        sleep_ms(timeout_ms < 1000 ? timeout_ms : 1000); return 0;
    }
    u16 alt = T->alt;
    T->lport = port; T->lalt = alt;
    int st = T->state;                           /* (4.7) одна проверка на всё: пока решаем, другая задача может принять пакет, и гость "дозвонится" — его нельзя сбросить */
    if (st == OPEN && T->fresh && !T->reset && (T->local_port == port || (alt && T->local_port == alt))) { T->fresh = 0; return 1; }   /* (4.5) дозвонился между двумя вызовами: раньше такого гостя сбрасывали */
    if (!(st == LISTEN && T->local_port == port) && !(st == SYN_RCVD && (T->local_port == port || (alt && T->local_port == alt)))) {
        if (st == OPEN && !T->reset) tcp_send(T, RST | ACK);
        T->local_port = port;
        rx_pick(T); tcb_fresh(T);
        T->remote_ip = 0;
        T->state = LISTEN;
    }
    if (T->state == LISTEN) {                    /* кто-то звонил, пока мы были заняты другим гостем */
        u32 now = timer_ticks(), best = 0;
        int k = -1;
        for (int i = 0; i < PEND_N; i++) {         /* (4.7) первым — кто ждёт дольше всех (раньше — кто в начале списка, и остальные не дожидались) */
            u32 w = now - pend[i].t;
            if (!pend[i].t || w > PEND_T || w < best || (pend[i].dport != port && (!alt || pend[i].dport != alt))) continue;
            best = w; k = i;
        }
        irq_off();                               /* (4.7) занять себя: вдруг в эту секунду звонит ещё кто-то */
        int mine = k >= 0 && pend[k].t && T->state == LISTEN;   /* и гостя: задач httpd несколько, его мог взять сосед */
        if (mine) { T->state = CLOSED; pend[k].t = 0; }
        irq_on();
        if (mine) {
            if (fw_allow(pend[k].ip, pend[k].dport)) accept_syn(T, pend[k].ip, pend[k].sport, pend[k].dport, pend[k].seq);
            else T->state = LISTEN;
        }
    }
    u32 end = timer_ticks() + timeout_ms / (1000 / TIMER_HZ) + 1;
    while (T->state != OPEN && timer_ticks() < end) { net_poll(); sleep_ms(10); }
    if (T->state == OPEN) { T->fresh = 0; return 1; }
    if (T->state == SYN_RCVD) return 0;          /* рукопожатие ещё идёт — в следующий раз */
    return 0;                                    /* LISTEN остаётся: порт открыт, пока служба жива */
}

/* Закончить по-хорошему: "я всё" (FIN) и немного подождать ответа */
void tcp_finish(void)
{
    struct tcb *T = TC();
    if (T->state == OPEN && !T->reset) {
        drain(T, 4 * TIMER_HZ);                  /* (4.5) сначала всё должно дойти */
        tcp_send(T, FIN | ACK);
        u32 t0 = timer_ticks(), again = 0;
        while (!T->peer_closed && !T->reset && timer_ticks() - t0 < TIMER_HZ) {
            net_poll(); sleep_ms(10);
            if (!again && T->una != T->snd_nxt && timer_ticks() - t0 > TIMER_HZ / 2) { again = 1; tcp_xmit(T, FIN | ACK, T->snd_nxt - 1, 0, 0); }
        }
    }
    T->state = CLOSED;
    T->alt = 0;
    if (aux_auto && T == &taux) { aux_auto = 0; aux_task = -1; }
}
/* (4.3) больше не слушать (служба закончила) */
void tcp_unlisten(void) { struct tcb *T = TC(); if (T->state == LISTEN || T->state == SYN_RCVD) T->state = CLOSED; T->alt = 0; T->lport = T->lalt = 0; }

/* Замок — для общих вещей (TLS, загрузки браузера): задачу убили с замком в руках — замок свободен */
void tcp_task_gone(int id)                       /* task.c: задачу убили */
{
    irq_off();
    if (busy && busy_task == id) { busy = 0; busy_task = -1; }
    if (side_on && side_task == id) { side_on = 0; if (tside) tside->state = CLOSED; }
    if (aux_task == id) { aux_task = -1; taux.state = CLOSED; aux_auto = 0; }
    if (id >= 0 && id < TASK_MAX) { if (tcbs[id].state == OPEN && !tcbs[id].reset) tcbs[id].reset = 1; tcbs[id].tx_len = 0; if (tcbs[id].direct) { tcbs[id].direct = 0; tcbs[id].tx = 0; tcbs[id].tx_size = 0; } tcbs[id].state = CLOSED; tcbs[id].alt = 0; tcbs[id].lport = tcbs[id].lalt = 0; }
    irq_on();
}
static int take_lock(void)
{
    irq_off();
    if (busy && busy_task >= 0 && busy_task != task_current() && !task_alive(busy_task)) busy = 0;
    int ok = !busy;
    if (ok) { busy = 1; busy_task = task_current(); }
    irq_on();
    return ok;
}
int tcp_trylock(void) { return take_lock(); }
void tcp_unlock(void) { irq_off(); if (busy_task == task_current() || busy_task < 0 || !task_alive(busy_task)) { busy = 0; busy_task = -1; } irq_on(); }
void tcp_lock_wait(void) { while (!take_lock()) sleep_ms(10); }   /* (4.3) дождаться замка */

void tcp_close(void)
{
    struct tcb *T = TC();
    if (T->state == OPEN && !T->reset) { drain(T, TIMER_HZ); tcp_send(T, T->peer_closed ? (FIN | ACK) : (RST | ACK)); }
    T->state = CLOSED;
    T->alt = 0;
}

/* ------------------------------------------------------------
   HTTP и HTTPS. Ответ — длина файла, или -1 (нет связи),
   -2 (ошибка шифрования, см. tls_error), -404 (нет файла)...
   ------------------------------------------------------------ */
char *http_loc_full; int http_loc_max;   /* (4.6) сюда — тот же адрес целиком (у GitHub он длиной 900 букв) */
char http_location[160];                /* куда перенаправил сервер (ответ 301/302) */
static int use_tls;

static int conn_write(const void *d, int n) { return use_tls ? tls_write(d, n) : tcp_write(d, n); }
static int conn_read(u8 *b, int n, int t)   { return use_tls ? tls_read(b, n, t) : tcp_read(b, n, t); }

/* Некоторые серверы шлют тело "кусками" (Transfer-Encoding: chunked):
   размер куска 16-ричным числом, перевод строки, сам кусок, и так
   до куска размера 0. Склеиваем куски обратно на том же месте. */
static int is_chunked(const u8 *h, int hlen)
{
    static const char want[] = "transfer-encoding: chunked";
    for (int i = 0; i + 26 <= hlen; i++) {
        int k = 0;
        while (k < 26 && (h[i + k] | 32) == want[k]) k++;      /* | 32 — буквы в строчные */
        if (k == 26) return 1;
    }
    return 0;
}

static int dechunk(u8 *b, int len)
{
    int in = 0, out = 0;
    while (in < len) {
        int size = 0, digits = 0;
        for (; in < len; in++, digits++) {
            int c = b[in] | 32;
            if (size > 0x7000000) size = 0x7000000;    /* (4.5) "FFFFFFFF" стал бы отрицательным — и memmove затёр бы ядро */
            if (c >= '0' && c <= '9') size = size * 16 + c - '0';
            else if (c >= 'a' && c <= 'f') size = size * 16 + c - 'a' + 10;
            else break;
        }
        while (in < len && b[in] != '\n') in++;       /* до конца строки с размером */
        in++;
        if (!digits || size <= 0 || in >= len) break;
        if (size > len - in) size = len - in;         /* страница обрезана */
        memmove(b + out, b + in, size);
        out += size;
        in += size + 2;                               /* кусок и его \r\n */
    }
    return out;
}

/* ------------------------------------------------------------
   Cookies: сайт присылает "Set-Cookie: имя=значение; ...", а мы
   в следующих запросах к этому сайту шлём "Cookie: имя=значение".
   Так сайты помнят, что вы вошли. Храним до 24 штук, до выключения.
   ------------------------------------------------------------ */
static struct { char host[48]; char nv[120]; } jar[24];
const char *http_post;                          /* не 0 — запрос POST с этими данными (формы браузера) */
int http_post_len = -1;  int http_last_status;                          /* (4.4) длина данных POST (-1 — до нуля, строка формы) */
const char *http_post_type;                      /* (4.4) Content-Type для POST (0 — форма) */
const char *http_post_hdrs;                      /* (4.4) другие заголовки скрипта ("K: V\r\n..."), 0 — нет */
const char *http_range;                         /* не 0 — "bytes=A-B": только часть файла (видео по сети) */
volatile int http_expect;                      /* (4.1) сколько байт придёт всего (заголовки + Content-Length); 0 — неизвестно */
u32 http_total;                                 /* полный размер файла из Content-Range (ответ 206) */

static void cookies_for(const char *host, char *out)
{
    int n = 0;
    out[0] = 0;
    for (int i = 0; i < 24; i++) {
        if (!jar[i].nv[0] || strcmp(jar[i].host, host)) continue;
        if (n == 0) { ksprintf(out, "Cookie: "); n = 8; }
        else { out[n++] = ';'; out[n++] = ' '; }
        int l = strlen(jar[i].nv);
        if (n + l + 4 > 990) break;
        memcpy(out + n, jar[i].nv, l); n += l;
    }
    if (n) { out[n++] = '\r'; out[n++] = '\n'; }
    out[n] = 0;
}

static void cookies_take(const char *host, const u8 *r, int len)
{
    for (int i = 0; i + 12 < len; i++) {
        if (r[i] == '\r' && r[i + 1] == '\n' && r[i + 2] == '\r') break;     /* заголовки кончились */
        if (r[i] != '\n' || (r[i + 1] | 32) != 's' || memcmp(r + i + 2, "et-", 3) || (r[i + 5] | 32) != 'c' || memcmp(r + i + 6, "ookie:", 6)) continue;
        int j = i + 12, k = 0;
        char nv[120];
        while (r[j] == ' ') j++;
        while (j < len && r[j] != ';' && r[j] != '\r' && r[j] != '\n' && k < 119) nv[k++] = r[j++];
        nv[k] = 0;
        int eq = 0;
        while (eq < k && nv[eq] != '=') eq++;
        if (!k || eq == k) continue;
        int slot = -1;
        for (int c = 0; c < 24; c++)                /* такое имя у этого сайта — заменить */
            if (jar[c].nv[0] && !strcmp(jar[c].host, host) && !memcmp(jar[c].nv, nv, eq + 1)) slot = c;
        for (int c = 0; c < 24 && slot < 0; c++) if (!jar[c].nv[0]) slot = c;
        if (slot < 0) slot = 0;
        ksprintf(jar[slot].host, "%s", host);
        ksprintf(jar[slot].nv, "%s", nv);
    }
}

static void (*active_progress)(int bytes);      /* у того, кто сейчас владеет соединением (фоновая загрузка — своя) */
int tls_connect_retry(const char *host, int (*reconnect)(void));
static u32 rc_ip; static u16 rc_port;
static int reconnect(void) { tcp_close(); return tcp_connect(rc_ip, rc_port); }   /* для повтора TLS другими ключами */
static int fetch_locked(u32 ip, u16 port, const char *host, const char *path, u8 *buf, int max, int flags)
{
    int big = (flags & HTTP_BIG) != 0;
    u8 *resp = big ? buf : (u8 *)BIG(9);            /* большой файл — сразу в buf, без буфера 256 КБ */
    const int resp_size = big ? max + 4096 : FILE_MAX + 2048;
    int trunc = flags & HTTP_TRUNC;
    int want_tls = (flags & HTTP_TLS) != 0;
    int reuse = ka_open && ka_T == TC() && ka_T->state == OPEN && !ka_T->reset && ka_T->remote_ip == ip && ka_ip == ip && ka_port == port && ka_tls == want_tls && !strcmp(ka_host, host) && (!http_post || http_post_len >= 0);   /* (4.6) и POST из скриптов: плеер YouTube качает видео ими */
    int tries = 0;
again:
    use_tls = want_tls;
    u32 t0 = timer_ticks(), t1, t2;
    if (reuse) { ka_open = 0; t1 = t2 = t0; }           /* по старому соединению */
    else {
        if (!tcp_connect(ip, port)) { static char lm[100]; ksprintf(lm, "http %s: can not connect (TCP)", host); klog(lm); return -1; }
        t1 = timer_ticks();
        rc_ip = ip; rc_port = port;
        if (use_tls && !tls_connect_retry(host, reconnect)) { static char lm[160]; ksprintf(lm, "http %s: TLS failed: %s", host, tls_error()); klog(lm); tcp_close(); return -2; }
        t2 = timer_ticks();
    }

    static char req[5400], ck[1000];   /* (4.4) адрес до 2048 + заголовки скрипта 1500 */
    cookies_for(host, ck);
    if (http_post)                                  /* форма: POST, данные — после заголовков */
    {   /* (4.4) Content-Type: "" — без него (двоичное тело из fetch, как в браузерах) */
        const char *pt = http_post_type ? http_post_type : "application/x-www-form-urlencoded";
        ksprintf(req, "POST %s HTTP/1.%d\r\nHost: %s\r\nUser-Agent: Runix/" RUNIX_VERSION "\r\nAccept: text/html, text/plain, */*\r\n%s"
                 "%s%s%sContent-Length: %d\r\n%.1500sConnection: %s\r\n\r\n", path, http_post_len >= 0, host, ck,
                 pt[0] ? "Content-Type: " : "", pt, pt[0] ? "\r\n" : "", http_post_len >= 0 ? http_post_len : (int)strlen(http_post), http_post_hdrs ? http_post_hdrs : "", http_post_len >= 0 ? "keep-alive" : "close");
    }
    else {
        /* (4.4) встроенный плеер YouTube требует адрес сайта-«хозяина» (без него — ошибка 153).
           Runix — приложение со своим сайтом, его и называем: честно, как делают приложения со встроенным плеером */
        const char *ref = !strcmp(host, "www.youtube.com") && !memcmp(path, "/embed/", 7) ? "Referer: https://runix-os.org/\r\n" : "";
        ksprintf(req, "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: Runix/" RUNIX_VERSION "\r\nAccept: text/html, text/plain, */*\r\n%s%s%s%s%s"
                 "Connection: keep-alive\r\n\r\n", path, host, ck, http_range ? "Range: " : "", http_range ? http_range : "", http_range ? "\r\n" : "", ref);
    }
    if (!conn_write(req, strlen(req))) {
        if (use_tls) tls_close();
        tcp_close();
        if (reuse && tries++ == 0) { reuse = 0; goto again; }   /* сервер уже закрыл старое — заново */
        return -1;
    }
    if (http_post && (http_post_len >= 0 ? http_post_len : (int)strlen(http_post)) && !conn_write(http_post, http_post_len >= 0 ? http_post_len : (int)strlen(http_post))) { tcp_close(); return -1; }

    int len = 0, ok = 0, too_big = 0, done = 0, hend = -1, clen = -1, chunked = 0, closing = 0;
    http_expect = 0;
    for (;;) {
        if (len == resp_size - 1) { ok = trunc; too_big = !trunc; break; }   /* буфер кончился */
        int n = conn_read(resp + len, resp_size - 1 - len, 10000);
        if (n < 0) {                                /* сервер всё отдал и закрыл */
            if (reuse && len == 0 && tries++ == 0) { if (use_tls) tls_close(); tcp_close(); reuse = 0; goto again; }
            ok = 1; closing = 1; break;
        }
        if (n == 0) { ok = len > 0 && trunc; break; }   /* 10 секунд тишины */
        len += n;
        if (active_progress) active_progress(len);
        if (hend < 0)                               /* заголовки пришли: длина тела, куски, "закрою" */
            for (int i = 0; i + 3 < len; i++)
                if (resp[i] == '\r' && resp[i + 1] == '\n' && resp[i + 2] == '\r' && resp[i + 3] == '\n') {
                    hend = i + 4;
                    chunked = is_chunked(resp, i);
                    for (int k = 0; k + 16 < i; k++) {
                        if (resp[k] != '\n') continue;
                        const u8 *h = resp + k + 1;
                        if ((h[0] | 32) == 'c' && !memcmp(h + 1, "ontent-", 7) && (h[8] | 32) == 'l' && !memcmp(h + 9, "ength:", 6)) {
                            const u8 *v = h + 15; while (*v == ' ') v++;
                            clen = 0; while (*v >= '0' && *v <= '9') { if (clen < 0x6000000) clen = clen * 10 + (*v - '0'); v++; }   /* не больше ~1.6 ГБ: число не переполнится */
                            http_expect = i + 4 + clen;     /* (4.1) весь ответ: для полосы загрузки */
                        }
                        if ((h[0] | 32) == 'c' && !memcmp(h + 1, "onnection:", 10)) { const u8 *v = h + 11; while (*v == ' ') v++; if ((*v | 32) == 'c') closing = 1; }
                        if ((h[0] | 32) == 'c' && !memcmp(h + 1, "ontent-", 7) && (h[8] | 32) == 'r' && !memcmp(h + 9, "ange:", 5)) {   /* bytes A-B/ВСЕГО */
                            const u8 *v = h + 14; while (*v && *v != '/' && *v != '\r') v++;
                            if (*v == '/') { u32 t = 0; v++; while (*v >= '0' && *v <= '9') t = t * 10 + (*v++ - '0'); http_total = t; }
                        }
                    }
                    int st = (resp[9] - '0') * 100 + (resp[10] - '0') * 10 + (resp[11] - '0');
                    if (st == 204 || st == 304 || (st >= 100 && st < 200)) clen = 0;
                    if (memcmp(resp, "HTTP/1.1", 8)) closing = 1;   /* старый сервер: держать нельзя */
                    break;
                }
        if (hend >= 0) {                            /* ответ кончился? */
            if (clen >= 0 && !chunked && len >= hend + clen) { done = 1; ok = 1; break; }
            if (chunked && len >= hend + 5 && !memcmp(resp + len - 5, "0\r\n\r\n", 5) &&
                (len == hend + 5 || resp[len - 6] == '\n')) { done = 1; ok = 1; break; }
        }
    }
    if (done && !closing && !too_big) {             /* оставить соединение открытым для следующего запроса */
        ka_open = 1; ka_T = TC(); ka_tls = use_tls; ka_ip = ip; ka_port = port;
        ksprintf(ka_host, "%s", strlen(host) < 63 ? host : "");
    } else {
        if (use_tls) tls_close();
        tcp_close();
    }
    {                                               /* замер: куда уходит время (команда log) */
        static char lm[160];
        u32 t3 = timer_ticks();
        ksprintf(lm, "http %s%s: tcp %d ms, tls %d ms, data %d ms, %d KB", host, path[0] && strlen(path) < 40 ? path : "/...",
                 (t1 - t0) * 10, (t2 - t1) * 10, (t3 - t2) * 10, len / 1024);
        klog(lm);
    }
    if (too_big) return -413;
    if (!ok) return -1;

    /* ответ: "HTTP/1.0 200 OK\r\n...заголовки...\r\n\r\nтело" */
    resp[len] = 0;
    if (len < 12 || memcmp(resp, "HTTP/1.", 7) != 0) return -1;
    int status = (resp[9] - '0') * 100 + (resp[10] - '0') * 10 + (resp[11] - '0');
    http_last_status = status;                       /* (4.4) для fetch() из JS: настоящий код ответа */
    http_location[0] = 0;
    if (status >= 300 && status < 400) {        /* перенаправление: ищем "Location:" */
        for (int i = 0; i + 10 < len; i++) {
            if (resp[i] == '\n' && (resp[i + 1] | 32) == 'l' && memcmp(resp + i + 2, "ocation:", 8) == 0) {
                int j = i + 10, n = 0;
                while (resp[j] == ' ') j++;
                while (j < len && resp[j] != '\r' && resp[j] != '\n' && n < 159) http_location[n++] = resp[j++];
                http_location[n] = 0;
                if (http_loc_full) {
                    int m = 0; j = i + 10; while (resp[j] == ' ') j++;
                    while (j < len && resp[j] != '\r' && resp[j] != '\n' && m < http_loc_max - 1) http_loc_full[m++] = resp[j++];
                    http_loc_full[m] = 0;
                }
                break;
            }
            if (resp[i] == '\r' && resp[i + 2] == '\r') break;     /* заголовки кончились */
        }
    }
    cookies_take(host, resp, len);                  /* сайт прислал Set-Cookie — запомнить */
    if (status != 200 && !(status == 206 && http_range)) return -status;
    for (int i = 0; i + 3 < len; i++)
        if (resp[i] == '\r' && resp[i + 1] == '\n' && resp[i + 2] == '\r' && resp[i + 3] == '\n') {
            int body = len - (i + 4);
            if (is_chunked(resp, i)) body = dechunk(resp + i + 4, body);
            if (body > max) {
                if (!trunc) return -413;        /* слишком большой */
                body = max;
            }
            memmove(buf, resp + i + 4, body);
            return body;
        }
    return -1;
}

/* Несколько задач (ruinst в консоли, Wi-Fi в фоне) могут захотеть
   скачать одновременно, а соединение у нас одно — ждём очереди */
void (*http_progress)(int bytes);

/* то же, но со своим "сколько скачано" (фоновая загрузка не мешает браузеру) */
int http_fetch_p(u32 ip, u16 port, const char *host, const char *path, u8 *buf, int max, int flags, void (*progress)(int))
{
    for (;;) {
        if (take_lock()) break;
        sleep_ms(20);
    }
    active_progress = progress;
    const char *post = http_post;
    if (progress && progress != http_progress) http_post = 0;   /* фоновая — всегда GET */
    int r = fetch_locked(ip, port, host, path, buf, max, flags);
    http_post = post;
    active_progress = 0;
    busy = 0;
    return r;
}
/* (4.4) POST из своей задачи (приложение YouTube: комментарии): данные ставим, уже взяв замок —
   общие http_post* не перепутаются с запросами браузера */
int http_post_p(u32 ip, u16 port, const char *host, const char *path, const char *body, int len, const char *ctype, u8 *buf, int max, int flags)
{
    for (;;) {
        if (take_lock()) break;
        sleep_ms(20);
    }
    const char *post = http_post, *pt = http_post_type, *ph = http_post_hdrs;
    int pl = http_post_len;
    http_post = body; http_post_len = len; http_post_type = ctype; http_post_hdrs = 0;
    active_progress = 0;
    int r = fetch_locked(ip, port, host, path, buf, max, flags);
    http_post = post; http_post_len = pl; http_post_type = pt; http_post_hdrs = ph;
    busy = 0;
    return r;
}
/* Часть файла: range = "bytes=A-B". Ответ 206; полный размер — в http_total */
int http_fetch_range(u32 ip, u16 port, const char *host, const char *path, const char *range, u8 *buf, int max, int flags)
{
    for (;;) {
        if (take_lock()) break;
        sleep_ms(20);
    }
    const char *post = http_post;
    http_post = 0; http_range = range; http_total = 0;
    active_progress = 0;
    int r = fetch_locked(ip, port, host, path, buf, max, flags);
    http_range = 0; http_post = post;
    busy = 0;
    return r;
}
int http_fetch(u32 ip, u16 port, const char *host, const char *path, u8 *buf, int max, int flags)
{
    return http_fetch_p(ip, port, host, path, buf, max, flags, http_progress);
}
int net_busy(void) { return busy; }                 /* соединение занято (идёт загрузка) */

int http_get(u32 ip, u16 port, const char *path, u8 *buf, int max)
{
    return http_fetch(ip, port, "runix", path, buf, max, 0);
}

/* (4.3) сырой запрос HTTP(S) для программ (SYS_NET 22): запрос целиком (метод, заголовки, тело)
   даёт программа, ответ — тоже целиком, с заголовками (Let's Encrypt: Replay-Nonce, Location).
   Ответ — длина или -1 (нет связи), -2 (TLS) */
int http_raw(const char *host, u16 port, int tls, const u8 *req, int rlen, u8 *out, int max)
{
    u32 ip = (host[0] >= '0' && host[0] <= '9') ? str_to_ip(host) : dns_lookup(host);
    if (!ip) return -1;
    while (!take_lock()) sleep_ms(20);              /* шифрование TLS — одно на всех */
    int len = -1;
    if (!tcp_connect(ip, port)) goto done;
    rc_ip = ip; rc_port = port;
    if (tls && !tls_connect_retry(host, reconnect)) { tcp_close(); len = -2; goto done; }
    use_tls = tls;
    if (!conn_write(req, rlen)) { if (tls) tls_close(); tcp_close(); goto done; }
    len = 0;
    for (;;) {
        if (len >= max - 1) break;
        int n = conn_read(out + len, max - 1 - len, 15000);
        if (n <= 0) break;
        len += n;
        int hend = -1, clen = -1;                    /* всё тело пришло (Content-Length) — не ждать закрытия */
        for (int i = 0; i + 3 < len; i++) if (out[i] == '\r' && out[i + 1] == '\n' && out[i + 2] == '\r' && out[i + 3] == '\n') { hend = i + 4; break; }
        if (hend > 0) for (int k = 0; k + 16 < hend; k++) if (out[k] == '\n' && (out[k + 1] | 32) == 'c' && !memcmp(out + k + 2, "ontent-", 7) && (out[k + 9] | 32) == 'l' && !memcmp(out + k + 10, "ength:", 6)) {
            const u8 *v = out + k + 16; while (*v == ' ') v++; clen = 0; while (*v >= '0' && *v <= '9') { if (clen < 0x6000000) clen = clen * 10 + (*v - '0'); v++; } }
        if (hend > 0 && clen >= 0 && len >= hend + clen) break;
    }
    out[len] = 0;
    if (tls) tls_close();
    tcp_close();
done:
    use_tls = 0;
    busy = 0;
    return len;
}
