/* ============================================================
   lxproc.inc — (4.7) несколько программ Linux сразу: fork, exec, wait, kill
   и ввод с клавиатуры. Часть lxbig.c.

   fork: таблицы страниц копируются, сами страницы — общие и "только читать";
   кто первым пишет, получает свою копию (fault_in). vfork и posix_spawn:
   память общая, родитель ждёт, пока потомок сделает exec или закончится.
   ============================================================ */
static void die_all(int code);
static int elf_map(const char *path, U64 at, U64 *entry, U64 *phdr, int *phn, U64 *end, U64 *bias, char *interp);
static int tid_of(int t) { return t == main_t ? cp()->pid : t + 100; }

/* ---------- память программы ---------- */
static U64 *tab_copy(U64 *t, int lvl, int *bad)       /* lvl: 3, 2 — таблицы таблиц, 1 — страницы. Прерывания выключены */
{
    u32 f = frame(); if (!f) { *bad = 1; return 0; }
    U64 *n = (U64 *)(U64)f; memset(n, 0, PG);
    for (int i = 0; i < 512 && !*bad; i++) {
        U64 x = t[i]; if (!x) continue;
        if (lvl > 1) { U64 *c = tab_copy((U64 *)(x & AMASK), lvl - 1, bad); if (c) n[i] = (U64)c | 7; continue; }
        if (x & OWN) { frc[(x & AMASK) >> 12]++; x &= ~2UL; t[i] = x; }
        n[i] = x;
    }
    return n;
}
static void tab_free(U64 *t, int lvl)
{
    for (int i = 0; i < 512; i++) { U64 x = t[i]; if (!x) continue; if (lvl > 1) tab_free((U64 *)(x & AMASK), lvl - 1); else if (x & OWN) frame_put((u32)(x & AMASK)); }
    frame_put((u32)(U64)t);
}
static struct mm *mm_new(void)
{
    U64 fl = irq_save(); struct mm *m = 0;
    for (int i = 0; i < NPROC; i++) if (!MMS[i].refs) { m = &MMS[i]; m->refs = 1; break; }
    if (m) {
        if (!m->m_v) m->m_v = pool_big(NVMA * sizeof(struct vma));   /* место под карту остаётся за ячейкой */
        u32 f = m->m_v ? frame() : 0;
        if (!f) { m->refs = 0; m = 0; }
        else { memset((void *)(U64)f, 0, PG); m->m_p4 = (U64 *)(U64)f; m->own = 1; m->m_nv = 0; m->m_b0 = m->m_b1 = 0; }
    }
    irq_restore(fl); return m;
}
static void mm_put(struct mm *m)
{
    U64 fl = irq_save();
    if (--m->refs == 0) {
        for (int i = 2; i < 256; i++) if (m->m_p4[i]) { tab_free((U64 *)(m->m_p4[i] & AMASK), 3); m->m_p4[i] = 0; }
        if (m->own) frame_put((u32)(U64)m->m_p4);
        m->m_nv = 0; tlb();
    }
    irq_restore(fl);
}

/* таблица файлов или память кончились: забыть файлы, которые никто не держит (содержимое диска прочитаем снова).
   Прерывания выключены; ответ — сколько страниц вернули */
static int gc_files(void)
{
    u8 *used = gc_used; int back = 0; u32 k = 0;
    if (io_busy) return 0;
    for (int i = 1; i < NOB; i++) if (O[i].kind == F_SOCK && O[i].rd != O[i].wr) return 0;     /* в сокете могут ехать открытые файлы */
    memset(used, 0, NFILE);
    for (int i = 0; i < NPROC; i++) if (PR[i].st && PR[i].p_fds) for (int j = 0; j < NFD; j++) if (PR[i].p_fds[j].kind == F_FILE || PR[i].p_fds[j].kind == F_DIR) used[PR[i].p_fds[j].fid] = 1;
    for (int i = 0; i < NPROC; i++) if (MMS[i].refs) for (int j = 0; j < MMS[i].m_nv; j++) used[MMS[i].m_v[j].fid] = 1;
    for (int i = 1; i < NFILE; i++) {
        struct lf *f = &files[i];
        if (f->kind == 0 || f->kind == 3 || timer_ticks() - f->born < TIMER_HZ || (f->kind == 2 && (f->dirty || under(f->path, "/tmp")))) used[i] = 1;
        if (!used[i]) f->kind = 0;
    }
    memset(heads, 0, HASHN * 4);
    for (u32 i = 1; i <= nce; i++) {
        struct ce c = ces[i];
        if (!used[c.fid]) { frame_put(c.fr); back++; continue; }
        u32 h = hs(c.fid, c.pg); c.next = heads[h]; ces[++k] = c; heads[h] = k;
    }
    nce = k; return back;
}

/* ---------- конец программы ---------- */
static void proc_end(int qi, int code)                 /* зовёт её главный поток, уже вышедший из программы (или reap — за него) */
{
    struct proc *q = &PR[qi]; int me = task_current(), was = pof[me];
    if (!q->p_dying) { q->p_dcode = code; q->p_dying = 1; }
    for (int k = 0; ; k++) {                          /* остальные потоки: сами уйдут на ближайшем вызове */
        int left = 0;
        for (int i = TASK_MAX; i < TASK_ALL; i++) if (i != me && pof[i] == qi) {
            if (k > 30 && !in_sys[i]) { task_kill(i); is_thr[i] = 0; lx_on[i] = 0; lx_fs[i] = 0; WT[i] = 0; FW[i].on = 0; pof[i] = 0; continue; }   /* считает и ничего не просит */
            left = 1; FW[i].on = 0; lx_stop(i);
        }
        if (!left) break;
        sleep_ms(10);
    }
    pof[me] = qi; for (int i = 0; i < NFD; i++) if (q->p_fds[i].kind) fd_close(i); pof[me] = was;
    U64 fl = irq_save(); if (was == qi) { U64 *z = (U64 *)(U64)paging_slot_dir_of(me); for (int i = 2; i < 256; i++) z[i] = 0; tlb(); } irq_restore(fl);
    mm_put(q->mm);
    fl = irq_save(); q->mm = &MMS[0];
    for (int i = 1; i < NPROC; i++) if (PR[i].st && PR[i].ppid == q->pid) { PR[i].ppid = 0; if (PR[i].st == 2) PR[i].st = 0; }   /* сироты: ждать их некому */
    if (was == qi) { lx_on[me] = 0; pof[me] = 0; }     /* ячейку сейчас могут отдать новой программе */
    q->vf = 0; q->p_dt = 0; q->st = q->ppid ? 2 : 0;
    irq_restore(fl); poke();
}
/* программу просили остановить, а она только считает и в ядро не заходит: остановить силой. Зовут из nap */
static void reap(void)
{
    for (int i = 1; i < NPROC; i++) {
        struct proc *q = &PR[i]; int m = q->p_main;
        if (q->st != 1 || !q->p_dt || timer_ticks() - q->p_dt < TIMER_HZ / 5 || in_sys[m] || pof[m] != i) continue;
        U64 fl = irq_save(); int mine = q->st == 1 && !in_sys[m]; if (mine) q->st = 4; irq_restore(fl);
        if (!mine) continue;
        task_kill(m); is_thr[m] = 0; lx_on[m] = 0; lx_fs[m] = 0; WT[m] = 0; FW[m].on = 0; pof[m] = 0;
        proc_end(i, q->p_dcode);
    }
}
static void proc_main(void)
{
    int t = task_current(), qi = thr_proc; struct start s = thr0; U64 fs = thr_fs, ct = thr_ctid; int set = thr_set;
    U64 fl = irq_save(); pof[t] = qi; main_t = t; p4_load(t); is_thr[t] = 0; clear_tid[t] = 0; FW[t].on = 0; lx_on[t] = 2; irq_restore(fl);
    lx_thread_ready(1);
    task_set_cr3(paging_slot_dir_of(t));
    u32 c = tramp_put(t, &s);
    set_fs(fs);
    thr_go = 0;
    if (set && uok(ct, 4, 1)) *(volatile u32 *)ct = cp()->pid;
    int code = lx_thread_enter(c, c + 1024);
    in_sys[t] = 1;
    proc_end(qi, code);
    lx_on[t] = 0; lx_fs[t] = 0; WT[t] = 0; in_sys[t] = 0;
    lx_thread_ready(0);
    task_set_cr3(0);
    pof[t] = 0;
}
static long do_fork(struct regs *r, U64 fl, U64 sp, U64 ptid, U64 ctid, U64 tls)
{
    struct proc *p = cp(), *q = 0; int qi = 0, bad = 0;
    U64 z = irq_save(); for (int i = 1; i < NPROC; i++) if (!PR[i].st) { q = &PR[qi = i]; q->st = 3; break; } irq_restore(z);
    if (!q) { klog("linux: too many programs"); return -EAGAIN; }
    if (!q->p_fds) { z = irq_save(); q->p_fds = pool_big(NFD * sizeof(struct lfd)); irq_restore(z); }
    if (!q->p_fds) { q->st = 0; return -ENOMEM; }
    if (fl & 0x100) { z = irq_save(); q->mm = p->mm; p->mm->refs++; irq_restore(z); }
    else {
        struct mm *m = mm_new(); if (!m) { q->st = 0; return -ENOMEM; }
        z = irq_save();
        for (int i = 2; i < 256 && !bad; i++) if (P4[i]) { U64 *c = tab_copy((U64 *)(P4[i] & AMASK), 3, &bad); if (c) m->m_p4[i] = (U64)c | 7; }
        memcpy(m->m_v, V, nv * sizeof(struct vma)); m->m_nv = nv; m->m_b0 = brk0; m->m_b1 = brk1;
        tlb(); irq_restore(z);
        q->mm = m;
        if (bad) { mm_put(m); q->mm = &MMS[0]; q->st = 0; klog("linux: not enough memory to start one more program"); return -ENOMEM; }
    }
    memcpy(q->p_fds, p->p_fds, NFD * sizeof(struct lfd)); for (int i = 0; i < NFD; i++) if (q->p_fds[i].kind) ob_ref(&q->p_fds[i], 1);
    memcpy(q->p_exe, p->p_exe, FS_PATH_MAX); memcpy(q->cwd, p->cwd, FS_PATH_MAX);
    q->p_dying = 0; q->p_dt = 0; q->p_dcode = 0; q->sig = 0; q->ppid = p->pid; q->vf = (fl & 0x4000) != 0;
    z = irq_save(); int pid = q->pid = ++next_pid; irq_restore(z);
    lockf(&thr_go); thr_proc = qi;
    memcpy(thr0.regs, r, 15 * 8); thr0.regs[14] = 0;      /* RAX = 0 — "я потомок" */
    thr0.rsp = sp ? sp : r->useresp; thr0.rip = r->eip + 2;
    thr_fs = fl & 0x80000 ? tls : lx_fs[task_current()];
    thr_ctid = ctid; thr_set = (fl & 0x1000000) != 0;
    q->st = 1;
    if ((fl & 0x100000) && uok(ptid, 4, 1)) *(u32 *)ptid = pid;
    int id = task_create_more("linux program", proc_main);
    if (id < 0) {
        thr_go = 0; q->st = 3; q->ppid = 0;
        for (int i = 0; i < NFD; i++) if (q->p_fds[i].kind) { ob_ref(&q->p_fds[i], -1); q->p_fds[i].kind = 0; }
        mm_put(q->mm); q->mm = &MMS[0]; q->st = 0; klog("linux: too many threads"); return -EAGAIN;
    }
    while (thr_go) yield();
    while (q->vf && q->st == 1 && q->pid == pid && !dying) nap(0);
    return pid;
}

/* ---------- ждать потомков и останавливать ---------- */
static long do_wait(int pid, U64 st, U64 info, U64 opt)   /* st — wait4, info — waitid */
{
    struct proc *me = cp();
    if ((st && !uok(st, 4, 1)) || (info && !uok(info, 128, 1))) return -EFAULT;
    for (;;) {
        int any = 0;
        for (int i = 1; i < NPROC; i++) {
            struct proc *q = &PR[i];
            if (!q->st || q->ppid != me->pid || (pid > 0 && q->pid != pid)) continue;
            any = 1; if (q->st != 2) continue;
            int n = q->pid, sg = q->sig, code = q->p_dcode & 255;
            if (st) *(u32 *)st = sg ? sg : code << 8;
            if (info) { u32 *v = (u32 *)info; memset(v, 0, 128); v[0] = 17; v[2] = sg ? 2 : 1; v[4] = n; v[5] = 1000; v[6] = sg ? sg : code; }
            if (!(opt & 0x1000000)) { q->ppid = 0; q->st = 0; }
            return info ? 0 : n;
        }
        if (!any) return -10;
        if (opt & 1) { if (info) memset((void *)info, 0, 128); return 0; }
        if (!nap(0)) return -4;
    }
}
static void proc_stop(struct proc *q, int sg)
{
    if (q->p_dying) return;
    q->sig = (u8)sg; q->p_dcode = 128 + sg; q->p_dt = timer_ticks() | 1; q->p_dying = 1;
    for (int i = TASK_MAX; i < TASK_ALL; i++) if (&PR[pof[i]] == q && lx_on[i]) FW[i].on = 0;
    poke(); lx_stop(q->p_main);
}
static long do_kill(int pid, int sg)                       /* 1 — это мы сами (дальше разберётся вызвавший) */
{
    if (sg < 0 || sg > 64) return -EINVAL;
    if (pid == cp()->pid || pid == 0) return sg ? 1 : 0;
    int n = 0;
    for (int i = 0; i < NPROC; i++) {
        struct proc *q = &PR[i]; if (!q->st || (pid > 0 && q->pid != pid) || (pid < 0 && (!i || q == cp()))) continue;
        n++; if (!sg || sg == 17 || sg == 18 || sg == 23 || sg == 28 || q->st != 1) continue;   /* CHLD, CONT, URG, WINCH — без обработчика ничего не делают */
        proc_stop(q, sg);
    }
    return n ? 0 : -3;
}

/* ---------- exec ---------- */
#define XB 0x40000u                               /* аргументы и окружение: до 256 КБ */
static u8 *xb; static volatile int xb_busy;
static long xstrs(U64 list, u32 *at, int *cnt)
{
    for (*cnt = 0; list; list += 8) {
        if (!uok(list, 8, 0)) return -EFAULT;
        U64 p = *(U64 *)list; if (!p) break;
        if (*at + 8 >= XB) return -7;
        long n = ustr(p, (char *)xb + *at, (int)(XB - *at)); if (n < 0) return n == -36 ? -7 : n;
        *at += (u32)n + 1; ++*cnt;
    }
    return 0;
}
static long xfile(const char *f, u8 *h, int n)              /* первые n байт программы */
{
    u32 z; int k = pstat(f, &z); if (k != 1) return k == 2 ? -EACCES : -ENOENT;
    int id = under(f, "/tmp") ? mfind(f) : file_new(1, f, z); if (!id) return -EMFILE;
    memset(h, 0, n); return file_io(id, 0, h, n, 0);
}
static long exec1(struct regs *r, U64 path, U64 argv, U64 envp)
{
    char f[FS_PATH_MAX], t[512], ld[FS_PATH_MAX], l[FS_PATH_MAX]; u8 h[256]; int t_ = task_current(), ac, ec; u32 at = 0;
    long e = ustr(path, t, sizeof(t)); if (e < 0) return e;
    e = lpaths(t, f, 0); if (e) return e;
    if ((e = xstrs(argv, &at, &ac)) < 0) return e;
    u32 a_end = at; if ((e = xstrs(envp, &at, &ec)) < 0) return e;
    for (int k = 0; ; k++) {
        if ((e = xfile(f, h, 255)) < 0) return e;
        if (h[0] != '#' || h[1] != '!') break;
        if (k == 4) return -40;
        h[255] = 0; char *p = (char *)h + 2, *a = 0; while (*p == ' ') p++; char *in = p;
        while (*p && *p != ' ' && *p != '\n' && *p != '\r') p++;
        if (*p == ' ') { *p++ = 0; while (*p == ' ') p++; a = p; while (*p && *p != '\n' && *p != '\r') p++; *p = 0; if (!*a) a = 0; } else *p = 0;
        /* argv: программа из #!, её довод, путь скрипта, остальное */
        u32 n0 = ac ? strlen((char *)xb) + 1 : 0, ni = strlen(in) + 1, na = a ? strlen(a) + 1 : 0, ns = strlen(t) + 1, add = ni + na + ns;
        if (at + add - n0 >= XB) return -7;
        memmove(xb + add, xb + n0, at - n0); memcpy(xb, in, ni); if (a) memcpy(xb + ni, a, na); memcpy(xb + ni + na, t, ns);
        at += add - n0; a_end += add - n0; ac += (a ? 2 : 1) + (ac ? 0 : 1);
        ksprintf_n(t, sizeof(t), "%s", in); if ((e = lpaths(t, f, 0))) return e;
    }
    (void)a_end;
    if (memcmp(h, "\x7f" "ELF\x02", 5) || *(u16 *)(h + 18) != 62) return -8;
    if (*(u16 *)(h + 16) != 3) { char m[200]; ksprintf_n(m, sizeof(m), "linux: %s needs fixed low addresses - Runix can not start such programs yet", f); klog(m); return -8; }
    for (int i = TASK_MAX; i < TASK_ALL; i++) if (i != t_ && pof[i] == pof[t_] && lx_on[i]) { klog("linux: exec while other threads are running - not supported yet"); return -EAGAIN; }
    struct mm *nm = mm_new(), *om = cp()->mm; if (!nm) return -ENOMEM;
    /* назад пути нет: старой памяти у программы больше не будет */
    U64 fl = irq_save(); cp()->mm = nm; p4_load(t_); tlb(); irq_restore(fl);
    mm_put(om); cp()->vf = 0; poke();
    ksprintf(exe, "%s", f);
    for (int i = 0; i < NFD; i++) if (fds[i].kind && fds[i].cx) fd_close(i);
    clear_tid[t_] = 0;
    U64 entry, phdr, end, bias, ie, ip, iend, ibias = 0; int phn, ipn; u32 rn; random_bytes((u8 *)&rn, 4); ld[0] = 0;
    if (!elf_map(f, 0x555500000000UL + ((U64)(rn & 0xFFFFF) << 12), &entry, &phdr, &phn, &end, &bias, ld)) { kprintf("\nCan not load the Linux program %s\n", f); goto bad; }
    brk0 = brk1 = (end + 0x1000000 + PG - 1) & ~(PG - 1); ie = entry;
    if (ld[0]) {
        ksprintf_n(l, FS_PATH_MAX, "%s/lib/%s", exedir, base_of(ld));
        if (!elf_map(l, 0, &ie, &ip, &ipn, &iend, &ibias, 0)) { kprintf("\nThe Linux program %s needs %s\n", f, l); goto bad; }
    }
    U64 top = 0x7FFFFFFDE000UL; if (vmap(top - 0x800000, 0x800000, 3, 0, 0, 0, 1) < 0) goto bad;
    U64 sp = top - 64, fn, plat, rnd; int n = strlen(f) + 1; sp -= n; memcpy((void *)sp, f, n); fn = sp;
    sp -= 8; memcpy((void *)sp, "x86_64", 7); plat = sp; sp -= 16; { u8 q[16]; random_bytes(q, 16); memcpy((void *)sp, q, 16); } rnd = sp;
    sp -= at; memcpy((void *)sp, xb, at); U64 str = sp;
    U64 aux[] = { 3, phdr, 4, 56, 5, phn, 6, 4096, 7, ibias, 8, 0, 9, entry, 11, 1000, 12, 1000, 13, 1000, 14, 1000, 15, plat, 17, 100, 23, 0, 25, rnd, 31, fn, 0, 0 };
    sp &= ~15UL; sp -= (1 + ac + 1 + ec + 1 + sizeof(aux) / 8) * 8; sp &= ~15UL;
    U64 *w = (U64 *)sp; *w++ = ac; u32 o = 0;
    for (int i = 0; i < ac + ec; i++) { if (i == ac) *w++ = 0; *w++ = str + o; o += strlen((char *)xb + o) + 1; }
    if (!ec) *w++ = 0;
    *w++ = 0; memcpy(w, aux, sizeof(aux));
    memset(r, 0, 15 * 8); r->eip = ie - 2; r->useresp = sp;     /* вход вернёт программу на eip + 2 */
    set_fs(0);
    return 0;
bad:
    xb_busy = 0; die_all(127); return 0;
}
static long do_exec(struct regs *r, U64 path, U64 argv, U64 envp)
{
    lockf(&xb_busy);
    if (!xb) { U64 fl = irq_save(); xb = pool_big(XB); irq_restore(fl); }
    long e = xb ? exec1(r, path, argv, envp) : -ENOMEM;
    xb_busy = 0; return e;
}
/* "закрыть при exec" — из флагов вызова, который дал номер v */
static void fd_flags(U64 nr, U64 a, U64 b, U64 c, U64 d, long v)
{
    U64 f = nr == 2 || nr == 290 || nr == 283 || nr == 41 ? b : nr == 257 ? c : nr == 291 ? a : nr == 319 ? (b & 1) << 19 : 0;
    if ((f & 0x80000) && v < NFD) fds[v].cx = 1;
    if (nr == 293 && (b & 0x80000)) fds[((int *)a)[0]].cx = fds[((int *)a)[1]].cx = 1;
    if (nr == 53 && (b & 0x80000)) fds[((int *)d)[0]].cx = fds[((int *)d)[1]].cx = 1;
}

/* ---------- клавиатура ----------
   Клавиши отдаёт только главная задача (у остальных их нет): она забирает их в кольцо, пока сама чего-то ждёт,
   и только если ввод кому-то нужен. Режим строки — как в Linux: Backspace, Ctrl+D; программа может включить "сырой" */
static u8 tq[1024]; static volatile u32 tq_r, tq_w, tq_line, tq_ask;   /* tq_line — досюда можно читать; tq_ask — когда просили */
static volatile int tq_eof, tq_pipe;                /* tq_pipe — ввод из трубы Runix: команда | программа */
static struct { u32 i, o, c, l; u8 line, cc[19]; } tio;
static void tty_start(void)
{
    tq_r = tq_w = tq_line = 0; tq_ask = 0; tq_eof = 0; tq_pipe = shell_stdin_read((char *)tq, 0) >= 0; memset(&tio, 0, sizeof(tio));
    tio.i = 0x500; tio.o = 5; tio.c = 0xBF; tio.l = 0x8A3B;       /* ICRNL IXON, OPOST ONLCR, CS8, ISIG ICANON ECHO... */
    static const u8 cc[] = { 3, 28, 127, 21, 4, 0, 1, 0, 17, 19, 26 }; memcpy(tio.cc, cc, sizeof(cc));
}
static void tq_put(const char *s) { for (; *s; s++) if (tq_w - tq_r < sizeof(tq)) tq[tq_w++ % sizeof(tq)] = (u8)*s; }
static void tty_key(int k)
{
    char s[8]; int n = 0, canon = tio.l & 2, echo = (tio.l & 8) != 0;
    if (k == 3 && (tio.l & 1)) { putch('\n'); PR[0].p_dcode = -5; PR[0].p_dying = 1; poke(); return; }   /* Ctrl+C: пока — всем сразу */
    if (canon && k == 4) { if (tq_w == tq_line) tq_eof = 1; tq_line = tq_w; return; }
    if (canon && k == 8) {
        if (tq_w == tq_line) return;
        do tq_w--; while (tq_w != tq_line && (tq[tq_w % sizeof(tq)] & 0xC0) == 0x80);
        if (echo) { putch(8); putch(' '); putch(8); }
        return;
    }
    if (k == '\r') k = '\n';
    const char *z = k == KEY_UP ? "\033[A" : k == KEY_DOWN ? "\033[B" : k == KEY_RIGHT ? "\033[C" : k == KEY_LEFT ? "\033[D" : k == KEY_HOME ? "\033[H" : k == KEY_END ? "\033[F" : k == KEY_DELETE ? "\033[3~" : 0;
    if (z) { if (!canon) tq_put(z); tq_line = canon ? tq_line : tq_w; return; }
    if (k >= 128 && !letter_key(k)) return;
    if (canon && k < 32 && k != '\n' && k != '\t') return;
    unsigned u = k < 128 ? (unsigned)k : (unsigned)code_to_cp(k);
    if (!canon && k == '\n') u = '\r'; if (!canon && k == 8) u = 127;
    if (!canon && u == '\r' && (tio.i & 0x100)) u = '\n';
    if (u < 0x80) s[n++] = (char)u; else if (u < 0x800) { s[n++] = (char)(0xC0 | u >> 6); s[n++] = (char)(0x80 | (u & 63)); }
    else { s[n++] = (char)(0xE0 | u >> 12); s[n++] = (char)(0x80 | (u >> 6 & 63)); s[n++] = (char)(0x80 | (u & 63)); }
    s[n] = 0; if (tq_w - tq_r + n > sizeof(tq) - 2 && k != '\n') return;
    tq_put(s); if (echo) putch((char)k);
    if (!canon || k == '\n') tq_line = tq_w;
}
static void tty_pump(void)
{
    if (!tq_ask || cw_on || task_current() != root_t || pof[root_t]) return;
    if (timer_ticks() - tq_ask > 2 * TIMER_HZ) { tq_ask = 0; return; }
    if (tq_pipe) {
        char q[256]; int k = (int)(sizeof(tq) - (tq_w - tq_r)); if (k <= 0) return; if (k > 256) k = 256;
        k = shell_stdin_read(q, k); if (k <= 0) tq_eof = 1; else { for (int i = 0; i < k; i++) tq[tq_w++ % sizeof(tq)] = (u8)q[i]; tq_line = tq_w; }
        poke(); return;
    }
    int n = 0; while (key_ready() && n++ < 64) tty_key(getkey());
    if (n) poke();
}
static int tty_ready(void) { if (cw_on) return 0; tq_ask = timer_ticks() | 1; tty_pump(); return tq_r != tq_line || tq_eof; }
static long tty_read(u8 *b, U64 len, int nowait)
{
    if (cw_on || !len) return 0;
    while (!tty_ready()) { if (nowait) return -EAGAIN; if (!nap(0)) return -4; }
    U64 fl = irq_save(); U64 n = 0; u8 q[256]; if (len > sizeof(q)) len = sizeof(q);
    if (tq_r == tq_line && !tq_pipe) tq_eof = 0;
    while (n < len && tq_r != tq_line) { u8 c = tq[tq_r++ % sizeof(tq)]; q[n++] = c; if (c == '\n' && (tio.l & 2)) break; }
    irq_restore(fl); memcpy(b, q, n); return (long)n;
}
static long tty_ioctl(u32 b, U64 c)
{
    if (b == 0x5401) { if (!uok(c, 36, 1)) return -EFAULT; memcpy((void *)c, &tio, 36); return 0; }
    if (b >= 0x5402 && b <= 0x5404) { if (!uok(c, 36, 0)) return -EFAULT; memcpy(&tio, (void *)c, 36); if (!(tio.l & 2)) tq_line = tq_w; return 0; }
    if (b == 0x540F) { if (!uok(c, 4, 1)) return -EFAULT; *(u32 *)c = PR[0].pid; return 0; }      /* чья сейчас консоль */
    if (b == 0x5410 || b == 0x540E || b == 0x540B) return 0;
    if (b == 0x541B) { if (!uok(c, 4, 1)) return -EFAULT; tty_ready(); *(u32 *)c = tq_line - tq_r; return 0; }
    return -ENOSYS;
}
