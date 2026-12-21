/* trgram.inc — (4.1) грамматика переводчика (подключается в tr.c).

   Сначала каждое слово (или фраза из 2-3 слов) — из словаря. Потом
   слова согласуем, как в языке, на который переводим:
   на русский — падежи после предлогов и глаголов ("в школу", "в саде"),
     род и число прилагательных и "мой/этот" (моя кошка, большие окна),
     спряжение и время глагола по подлежащему (она открыла, дети играют),
     "у меня есть", "мне нужно";
   на английский — прошедшее время (played, went), -s у глагола (reads),
     множественное число (cats, children), to перед глаголом (want to eat),
     am/is/are (I am a student), don't/didn't, "в школу" -> to school.
   Русские буквы в программе пишем в UTF-8, а сравниваем в кодах Runix
   (R() переводит). */

/* ---------- строки в кодах Runix ---------- */
static const char *tr_chr(const char *s, int c) { for (; *s; s++) if (*s == (char)c) return s; return c ? 0 : s; }
#define strchr tr_chr
static char rb_[32][96];
static int ri_;
static const char *R(const char *u) { char *b = rb_[ri_++ & 31]; utf8_to_codes(u, b, 96); return b; }
static void cpy(char *d, const char *s, int max) { ksprintf_n(d, max, "%s", s); }
static void app(char *d, const char *s, int max) { int n = strlen(d); if (n < max - 1) ksprintf_n(d + n, max - n, "%s", s); }
static int eqr(const char *w, const char *u) { return !strcmp(w, R(u)); }
static int endr(const char *w, const char *u) { const char *e = R(u); int n = strlen(w), l = strlen(e); return n >= l && !strcmp(w + n - l, e); }
static int lastin(const char *w, int back, const char *set_u)   /* буква №back с конца — из набора? */
{
    int n = strlen(w);
    if (n < back) return 0;
    u8 c = w[n - back];
    for (const char *s = R(set_u); *s; s++) if ((u8)*s == c) return 1;
    return 0;
}
static void dropadd(char *w, int drop, const char *u, int max) { int n = strlen(w); w[n > drop ? n - drop : 0] = 0; app(w, R(u), max); }
static int in_list(const char *w, const char *const *l) { for (; *l; l++) if (eqr(w, *l)) return 1; return 0; }
static int vowel(int c) { const char *v = R("аеёиоуыэюяАЕЁИОУЫЭЮЯ"); for (; *v; v++) if ((u8)*v == c) return 1; return 0; }
static void lowcopy(char *d, const char *s, int n, int max) { int k = 0; for (; k < n && k < max - 1; k++) d[k] = up2low[(u8)s[k]]; d[k] = 0; }
static int en_eq(const char *w, const char *const *l) { for (int i = 0; l[i]; i++) if (!strcmp(w, l[i])) return i; return -1; }
static int ends_en(const char *w, const char *e) { int n = strlen(w), l = strlen(e); return n >= l && !strcmp(w + n - l, e); }

/* ================= русские формы ================= */
enum { NOM, GEN, DAT, ACC, INS, PRE };
static int plural_only(const char *n)
{
    static const char *const l[] = { "дети", "люди", "деньги", "очки", "ножницы", "брюки", "джинсы", "мужчины", "женщины", "ноги", "зубы", "мыши", "каникулы", 0 };
    return in_list(n, l);
}
static int animate(const char *n)
{
    static const char *const l[] = { "кот", "пёс", "пес", "друг", "брат", "отец", "мальчик", "человек", "сын", "дед", "учитель", "врач", "король",
        "конь", "медведь", "волк", "муж", "ребёнок", "ребенок", "слон", "лев", "тигр", "кит", "ученик", "студент", "доктор", "дети", "люди",
        "мужчины", "женщины", "мыши", "сестра", "мама", "папа", "мать", "бабушка", "дедушка", "девочка", "подруга", "жена", "собака", "кошка",
        "птица", "учительница", "девушка", "тётя", "тетя", "дядя", "внук", "внучка", "друзья", "женщина", "мужчина", 0 };
    return in_list(n, l);
}
static int noun_gender(const char *n)
{
    static const char *const masc_a[] = { "папа", "дядя", "мужчина", "дедушка", "юноша", 0 };
    static const char *const masc_soft[] = { "день", "словарь", "учитель", "конь", "рубль", "гость", "путь", "огонь", "дождь", "корабль",
        "автомобиль", "календарь", "портфель", "медведь", "зверь", "ноль", "король", "писатель", "житель", "родитель", "водитель",
        "гвоздь", "олень", "камень", "уровень", "корень", "парень", "январь", "февраль", "апрель", "июнь", "июль", "сентябрь", "октябрь",
        "ноябрь", "декабрь", "контроль", "стиль", "лебедь", "пень", "ремень", 0 };
    if (in_list(n, masc_a)) return 0;
    if (endr(n, "мя")) return 2;
    if (endr(n, "а") || endr(n, "я")) return 1;
    if (endr(n, "о") || endr(n, "е") || endr(n, "ё")) return 2;
    if (endr(n, "ь")) return in_list(n, masc_soft) ? 0 : 1;
    return 0;
}
/* тип существительного: C согласная, J -й, S -ь муж., F -ь жен., A -а, Y -я, O -о, E -е, M -мя */
static int noun_type(const char *n, int g)
{
    if (endr(n, "мя")) return 'M';
    if (endr(n, "й")) return 'J';
    if (endr(n, "ь")) return g ? 'F' : 'S';
    if (endr(n, "а")) return 'A';
    if (endr(n, "я")) return 'Y';
    if (endr(n, "о")) return 'O';
    if (endr(n, "е") || endr(n, "ё")) return 'E';
    return 'C';
}
static void noun_form(const char *n, int g, int pl, int c, char *o)
{
    cpy(o, n, 96);
    if ((!c && !pl) || strlen(n) < 2) return;
    int an = animate(n);
    if (plural_only(n)) {
        if (!c) return;
        if (eqr(n, "дети") || eqr(n, "люди")) { static const char *const e[] = { "", "ей", "ям", "ей", "ьми", "ях" }; dropadd(o, 1, e[c], 96); return; }
        if (c == ACC && !an) return;
        static const char *const e[] = { "", "", "ам", "", "ами", "ах" };
        if (c == GEN || c == ACC) return;                /* родительный мн. — сложный: оставим как есть */
        dropadd(o, 1, e[c], 96);
        return;
    }
    int t = noun_type(n, g);
    int vel = lastin(n, t == 'C' ? 1 : 2, "гкхжшчщ"), hush = lastin(n, t == 'C' ? 1 : 2, "жшчщц");
    if (!pl) {
        if (c == ACC && an && (t == 'C' || t == 'J' || t == 'S')) c = GEN;   /* вижу кота */
        switch (t) {
        case 'C': { static const char *const e[] = { "", "а", "у", "", "ом", "е" }; app(o, R(c == INS && hush ? "ем" : e[c]), 96); break; }
        case 'J': { static const char *const e[] = { "й", "я", "ю", "й", "ем", "е" }; dropadd(o, 1, e[c], 96); break; }
        case 'S': { static const char *const e[] = { "ь", "я", "ю", "ь", "ем", "е" }; dropadd(o, 1, e[c], 96); break; }
        case 'F': { static const char *const e[] = { "ь", "и", "и", "ь", "ью", "и" }; dropadd(o, 1, e[c], 96); break; }
        case 'A': { static const char *const e[] = { "а", "ы", "е", "у", "ой", "е" };
                    dropadd(o, 1, c == GEN && vel ? "и" : c == INS && hush ? "ей" : e[c], 96); break; }
        case 'Y': { static const char *const e[] = { "я", "и", "е", "ю", "ей", "е" };
                    int ia = endr(n, "ия"); dropadd(o, 1, ia && (c == DAT || c == PRE) ? "и" : e[c], 96); break; }
        case 'O': { static const char *const e[] = { "о", "а", "у", "о", "ом", "е" }; dropadd(o, 1, e[c], 96); break; }
        case 'E': { static const char *const e[] = { "е", "я", "ю", "е", "ем", "е" };
                    int ie = endr(n, "ие"); dropadd(o, 1, ie && c == PRE ? "и" : e[c], 96); break; }
        case 'M': { static const char *const e[] = { "я", "ени", "ени", "я", "енем", "ени" }; dropadd(o, 1, e[c], 96); break; }
        }
        return;
    }
    /* множественное */
    static const char *const irr[][2] = { { "дом", "дома" }, { "город", "города" }, { "лес", "леса" }, { "глаз", "глаза" }, { "друг", "друзья" },
        { "брат", "братья" }, { "стул", "стулья" }, { "лист", "листья" }, { "сын", "сыновья" }, { "человек", "люди" }, { "ребёнок", "дети" },
        { "ребенок", "дети" }, { "цвет", "цвета" }, { "поезд", "поезда" }, { "учитель", "учителя" }, { "вечер", "вечера" }, { "номер", "номера" },
        { "адрес", "адреса" }, { "остров", "острова" }, { "звезда", "звёзды" }, { "день", "дни" }, { "отец", "отцы" }, { "палец", "пальцы" }, { 0, 0 } };
    if (c == ACC && an) c = GEN;
    if (c == NOM || c == ACC) {
        for (int i = 0; irr[i][0]; i++) if (eqr(n, irr[i][0])) { cpy(o, R(irr[i][1]), 96); return; }
        switch (t) {
        case 'C': app(o, R(vel ? "и" : "ы"), 96); break;
        case 'J': case 'S': case 'F': case 'Y': dropadd(o, 1, "и", 96); break;
        case 'A': dropadd(o, 1, vel ? "и" : "ы", 96); break;
        case 'O': dropadd(o, 1, lastin(n, 2, "кгх") ? "и" : "а", 96); break;
        case 'E': dropadd(o, 1, "я", 96); break;
        case 'M': dropadd(o, 1, "ена", 96); break;
        }
        return;
    }
    if (eqr(n, "человек") || eqr(n, "ребёнок") || eqr(n, "ребенок")) { noun_form(R(eqr(n, "человек") ? "люди" : "дети"), 0, 1, c, o); return; }
    int soft = t == 'J' || t == 'S' || t == 'F' || t == 'Y' || t == 'E';
    if (t != 'C') o[strlen(o) - 1] = 0;
    if (t == 'M') { app(o, R(c == GEN ? "ён" : c == DAT ? "енам" : c == INS ? "енами" : "енах"), 96); return; }
    if (c == GEN) {
        switch (t) {
        case 'C': app(o, R(hush && !lastin(n, 1, "ц") ? "ей" : lastin(n, 1, "ц") ? "ев" : "ов"), 96); break;
        case 'J': app(o, R("ев"), 96); break;
        case 'S': case 'F': app(o, R("ей"), 96); break;
        case 'Y': app(o, R(endr(n, "ия") ? "й" : "ь"), 96); if (endr(n, "ия")) o[strlen(o) - 2] = 0, app(o, R("ий"), 96); break;
        case 'E': if (endr(n, "ие")) app(o, R("й"), 96); else app(o, R("ей"), 96); break;
        default: break;                                 /* школ, окон(о) — как есть */
        }
        return;
    }
    static const char *const hard[] = { "", "", "ам", "", "ами", "ах" }, *const sft[] = { "", "", "ям", "", "ями", "ях" };
    app(o, R(soft ? sft[c] : hard[c]), 96);
}
static void adj_form(const char *a, int g, int pl, int c, int anim, char *o)
{
    cpy(o, a, 96);
    int k = pl ? 3 : g, cc = c;
    if (c == ACC && (k == 0 || k == 3) && anim) cc = GEN;
    if (k == 0 && (cc == NOM || cc == ACC)) return;
    int soft = endr(a, "ий") && !lastin(a, 3, "гкхжшчщ"), stressed = endr(a, "ой");
    int vel = lastin(a, 3, "гкхжшчщ"), hush = lastin(a, 3, "жшчщц");
    static const char *const H[4][6] = { { "ый", "ого", "ому", "ый", "ым", "ом" }, { "ая", "ой", "ой", "ую", "ой", "ой" },
                                         { "ое", "ого", "ому", "ое", "ым", "ом" }, { "ые", "ых", "ым", "ые", "ыми", "ых" } };
    static const char *const S[4][6] = { { "ий", "его", "ему", "ий", "им", "ем" }, { "яя", "ей", "ей", "юю", "ей", "ей" },
                                         { "ее", "его", "ему", "ее", "им", "ем" }, { "ие", "их", "им", "ие", "ими", "их" } };
    char e[12];
    cpy(e, R(soft ? S[k][cc] : H[k][cc]), 12);
    if (vel && (u8)e[0] == (u8)R("ы")[0]) e[0] = R("и")[0];
    if (hush && !stressed && (u8)e[0] == (u8)R("о")[0]) e[0] = R("е")[0];   /* хорошего, хорошее */
    o[strlen(o) - 2] = 0;
    app(o, e, 96);
}
static int det_form(const char *d, int g, int pl, int c, int anim, char *o)
{
    int k = pl ? 3 : g, cc = c == ACC && (k == 0 || k == 3) && anim ? GEN : c;
    static const char *const MOY[4][6] = { { "й", "его", "ему", "й", "им", "ём" }, { "я", "ей", "ей", "ю", "ей", "ей" },
                                           { "ё", "его", "ему", "ё", "им", "ём" }, { "и", "их", "им", "и", "ими", "их" } };
    static const char *const NASH[4][6] = { { "", "его", "ему", "", "им", "ем" }, { "а", "ей", "ей", "у", "ей", "ей" },
                                            { "е", "его", "ему", "е", "им", "ем" }, { "и", "их", "им", "и", "ими", "их" } };
    static const char *const ETOT[4][6] = { { "от", "ого", "ому", "от", "им", "ом" }, { "а", "ой", "ой", "у", "ой", "ой" },
                                            { "о", "ого", "ому", "о", "им", "ом" }, { "и", "их", "им", "и", "ими", "их" } };
    static const char *const TOT[4][6] = { { "от", "ого", "ому", "от", "ем", "ом" }, { "а", "ой", "ой", "у", "ой", "ой" },
                                           { "о", "ого", "ому", "о", "ем", "ом" }, { "е", "ех", "ем", "е", "еми", "ех" } };
    static const char *const VES[4][6] = { { "весь", "всего", "всему", "весь", "всем", "всём" }, { "вся", "всей", "всей", "всю", "всей", "всей" },
                                           { "всё", "всего", "всему", "всё", "всем", "всём" }, { "все", "всех", "всем", "все", "всеми", "всех" } };
    if (eqr(d, "мой") || eqr(d, "твой") || eqr(d, "свой")) { cpy(o, d, 96); dropadd(o, 1, MOY[k][cc], 96); return 1; }
    if (eqr(d, "наш") || eqr(d, "ваш")) { cpy(o, d, 96); app(o, R(NASH[k][cc]), 96); return 1; }
    if (eqr(d, "этот")) { cpy(o, R("эт"), 96); app(o, R(ETOT[k][cc]), 96); return 1; }
    if (eqr(d, "тот")) { cpy(o, R("т"), 96); app(o, R(TOT[k][cc]), 96); return 1; }
    if (eqr(d, "весь") || eqr(d, "все") || eqr(d, "всё")) { cpy(o, R(VES[k][cc]), 96); return 1; }
    return 0;
}
static int is_det(const char *d)
{
    static const char *const l[] = { "мой", "твой", "свой", "наш", "ваш", "этот", "тот", "весь", 0 };
    return in_list(d, l);
}
/* я ты он она оно мы вы они это: падеж; after_prep — "с ним", "у него" */
static int pron_form(const char *p, int c, int after_prep, char *o)
{
    static const char *const P[][7] = {
        { "я", "я", "меня", "мне", "меня", "мной", "мне" }, { "ты", "ты", "тебя", "тебе", "тебя", "тобой", "тебе" },
        { "он", "он", "его", "ему", "его", "им", "нём" }, { "она", "она", "её", "ей", "её", "ей", "ней" },
        { "оно", "оно", "его", "ему", "его", "им", "нём" }, { "это", "это", "его", "ему", "его", "им", "нём" },
        { "мы", "мы", "нас", "нам", "нас", "нами", "нас" }, { "вы", "вы", "вас", "вам", "вас", "вами", "вас" },
        { "они", "они", "их", "им", "их", "ими", "них" }, { 0 } };
    for (int i = 0; P[i][0]; i++)
        if (eqr(p, P[i][0])) {
            cpy(o, R(P[i][c + 1]), 96);
            if (after_prep && c != NOM && i >= 2 && i != 6 && i != 7 && c != PRE) {   /* его -> него, им -> ним */
                char t[96]; cpy(t, R("н"), 96); app(t, o, 96);
                if (eqr(o, "её")) cpy(t, R("неё"), 96);
                cpy(o, t, 96);
            }
            return 1;
        }
    return 0;
}

/* ---------- глаголы ---------- */
static const char *const VIRR[] = {
    "есть|ем|ешь|ест|едим|едите|едят|ел|ела|ело|ели", "пить|пью|пьёшь|пьёт|пьём|пьёте|пьют|пил|пила|пило|пили",
    "жить|живу|живёшь|живёт|живём|живёте|живут|жил|жила|жило|жили", "идти|иду|идёшь|идёт|идём|идёте|идут|шёл|шла|шло|шли",
    "хотеть|хочу|хочешь|хочет|хотим|хотите|хотят", "мочь|могу|можешь|может|можем|можете|могут|мог|могла|могло|могли",
    "бежать|бегу|бежишь|бежит|бежим|бежите|бегут", "писать|пишу|пишешь|пишет|пишем|пишете|пишут",
    "спать|сплю|спишь|спит|спим|спите|спят", "дать|дам|дашь|даст|дадим|дадите|дадут",
    "давать|даю|даёшь|даёт|даём|даёте|дают", "брать|беру|берёшь|берёт|берём|берёте|берут",
    "ехать|еду|едешь|едет|едем|едете|едут", "петь|пою|поёшь|поёт|поём|поёте|поют",
    "быть|буду|будешь|будет|будем|будете|будут|был|была|было|были", "видеть|вижу|видишь|видит|видим|видите|видят",
    "сказать|скажу|скажешь|скажет|скажем|скажете|скажут", "искать|ищу|ищешь|ищет|ищем|ищете|ищут",
    "плакать|плачу|плачешь|плачет|плачем|плачете|плачут", "нести|несу|несёшь|несёт|несём|несёте|несут|нёс|несла|несло|несли",
    "вести|веду|ведёшь|ведёт|ведём|ведёте|ведут|вёл|вела|вело|вели", "расти|расту|растёшь|растёт|растём|растёте|растут|рос|росла|росло|росли",
    "взять|возьму|возьмёшь|возьмёт|возьмём|возьмёте|возьмут", "начать|начну|начнёшь|начнёт|начнём|начнёте|начнут|начал|начала|начало|начали",
    "понять|пойму|поймёшь|поймёт|поймём|поймёте|поймут|понял|поняла|поняло|поняли",
    "прийти|приду|придёшь|придёт|придём|придёте|придут|пришёл|пришла|пришло|пришли",
    "найти|найду|найдёшь|найдёт|найдём|найдёте|найдут|нашёл|нашла|нашло|нашли",
    "пойти|пойду|пойдёшь|пойдёт|пойдём|пойдёте|пойдут|пошёл|пошла|пошло|пошли",
    "уйти|уйду|уйдёшь|уйдёт|уйдём|уйдёте|уйдут|ушёл|ушла|ушло|ушли", "лететь|лечу|летишь|летит|летим|летите|летят",
    "мыть|мою|моешь|моет|моем|моете|моют", "ждать|жду|ждёшь|ждёт|ждём|ждёте|ждут", "звать|зову|зовёшь|зовёт|зовём|зовёте|зовут",
    "помочь|помогу|поможешь|поможет|поможем|поможете|помогут|помог|помогла|помогло|помогли", "стоять|стою|стоишь|стоит|стоим|стоите|стоят",
    "сидеть|сижу|сидишь|сидит|сидим|сидите|сидят", "смотреть|смотрю|смотришь|смотрит|смотрим|смотрите|смотрят",
    "открыть|открою|откроешь|откроет|откроем|откроете|откроют", "закрыть|закрою|закроешь|закроет|закроем|закроете|закроют",
    "надеть|надену|наденешь|наденет|наденем|наденете|наденут", "стать|стану|станешь|станет|станем|станете|станут",
    "встать|встану|встанешь|встанет|встанем|встанете|встанут", "слышать|слышу|слышишь|слышит|слышим|слышите|слышат",
    "держать|держу|держишь|держит|держим|держите|держат", "лежать|лежу|лежишь|лежит|лежим|лежите|лежат",
    "кричать|кричу|кричишь|кричит|кричим|кричите|кричат", "учить|учу|учишь|учит|учим|учите|учат", 0 };
static int virr(const char *v, int idx, char *o)
{
    char e[300];
    for (int i = 0; VIRR[i]; i++) {
        utf8_to_codes(VIRR[i], e, sizeof e);
        int f = 0;
        char *p = e, *q;
        q = p; while (*q && *q != '|') q++;
        if ((int)(q - p) != (int)strlen(v) || memcmp(p, v, q - p)) continue;
        for (;;) {
            if (!*q) return 0;
            p = q + 1; q = p; while (*q && *q != '|') q++;
            if (f == idx) { int l = q - p; memcpy(o, p, l); o[l] = 0; return 1; }
            f++;
        }
    }
    return 0;
}
static void mutate(char *s)                     /* 1-е лицо 2-го спряжения: ходить -> хожу, любить -> люблю */
{
    if (endr(s, "ст")) { dropadd(s, 2, "щ", 96); return; }
    if (endr(s, "д") || endr(s, "з")) { dropadd(s, 1, "ж", 96); return; }
    if (endr(s, "т")) { dropadd(s, 1, "ч", 96); return; }
    if (endr(s, "с")) { dropadd(s, 1, "ш", 96); return; }
    if (lastin(s, 1, "бпвмф")) app(s, R("л"), 96);
}
static void verb_present(const char *v, int idx, char *o)   /* idx: 0 я, 1 ты, 2 он, 3 мы, 4 вы, 5 они */
{
    if (virr(v, idx, o)) return;
    char b[96];
    cpy(b, v, 96);
    int refl = 0;
    if (endr(b, "ся") || endr(b, "сь")) { refl = 1; b[strlen(b) - 2] = 0; }
    static const char *const e1[6] = { "ю", "ешь", "ет", "ем", "ете", "ют" }, *const e2[6] = { "ю", "ишь", "ит", "им", "ите", "ят" };
    static const char *const first_et[] = { "уметь", "иметь", "болеть", "успеть", "жалеть", "владеть", "греть", "петь", 0 };
    if (virr(b, idx, o)) {}
    else if (endr(b, "овать") || endr(b, "евать")) { cpy(o, b, 96); dropadd(o, 5, endr(b, "овать") ? "у" : "ю", 96); app(o, R(e1[idx]), 96); }
    else if (endr(b, "авать")) { cpy(o, b, 96); dropadd(o, 3, "", 96); app(o, R(e1[idx]), 96); }
    else if (endr(b, "ить") || (endr(b, "еть") && !in_list(b, first_et)) || (endr(b, "ать") && lastin(b, 4, "жшчщ"))) {
        cpy(o, b, 96);
        o[strlen(o) - 3] = 0;
        if (idx == 0) { mutate(o); app(o, R(lastin(o, 1, "жшчщ") ? "у" : "ю"), 96); }
        else if (idx == 5) app(o, R(lastin(o, 1, "жшчщ") ? "ат" : "ят"), 96);
        else app(o, R(e2[idx]), 96);
    }
    else if (endr(b, "ть")) { cpy(o, b, 96); o[strlen(o) - 2] = 0; app(o, R(e1[idx]), 96); }
    else { cpy(o, v, 96); return; }
    if (refl) app(o, R(vowel((u8)o[strlen(o) - 1]) ? "сь" : "ся"), 96);
}
static void verb_past(const char *v, int g, int pl, char *o)
{
    int idx = 6 + (pl ? 3 : g);
    if (virr(v, idx, o)) return;
    char b[96];
    cpy(b, v, 96);
    int refl = 0;
    if (endr(b, "ся") || endr(b, "сь")) { refl = 1; b[strlen(b) - 2] = 0; }
    if (virr(b, idx, o)) {}
    else if (endr(b, "ть") || endr(b, "ти")) { cpy(o, b, 96); o[strlen(o) - 2] = 0; app(o, R(pl ? "ли" : g == 1 ? "ла" : g == 2 ? "ло" : "л"), 96); }
    else { cpy(o, v, 96); return; }
    if (refl) app(o, R(pl || g ? "сь" : "ся"), 96);
}
static int ru_verb(const char *w)
{
    static const char *const nouns[] = { "мать", "тетрадь", "кровать", "площадь", "память", "сеть", "смерть", "часть", "власть", "нить",
        "печать", "скатерть", "дочь", "ночь", "печь", "речь", "помощь", "вещь", "мышь", "лошадь", "медведь", "новость", "радость", "сталь", 0 };
    if (in_list(w, nouns) || (endr(w, "ость") && !eqr(w, "есть")) || (endr(w, "есть") && !eqr(w, "есть") && !eqr(w, "сесть"))) return 0;
    return endr(w, "ть") || endr(w, "ти") || endr(w, "чь") || endr(w, "ться") || endr(w, "тись");
}
static int ru_adj(const char *w)
{
    static const char *const no[] = { "мой", "твой", "свой", "другой"/* прилагательное, но склоняется так же — оставим */, "герой", "покой", "бой", "строй", "слой", "край", 0 };
    if (strlen(w) < 4 || in_list(w, no)) return eqr(w, "другой");
    return endr(w, "ый") || endr(w, "ий") || endr(w, "ой");
}
static int ru_fixed(const char *w)              /* не склоняется: наречия и т.п. */
{
    static const char *const l[] = { "сегодня", "завтра", "вчера", "сейчас", "здесь", "там", "тут", "очень", "тоже", "также", "всегда",
        "никогда", "уже", "ещё", "еще", "только", "просто", "тогда", "потом", "где", "куда", "когда", "как", "почему", "что", "кто", "это",
        "да", "нет", "привет", "пока", "спасибо", "пожалуйста", "вместе", "много", "мало", "хорошо", "плохо", "быстро", "медленно", "громко",
        "тихо", "рано", "поздно", "дома", "домой", "утром", "вечером", "днём", "днем", "ночью", "снова", "опять", "конечно", "наверное",
        "теперь", "иногда", "часто", "редко", "везде", "и", "или", "но", "а", "не", "бы", "ли", "же", "его", "её", "ее", "их", "нужно", "надо",
        "можно", "должен", "должна", "должны", "до свидания", "как дела", "сколько", "здорово", "отлично", "вперёд", "назад", "внизу", "вверху",
        "далеко", "близко", "почти", "совсем", "давай", 0 };
    return in_list(w, l);
}

/* иду -> идти (настоящее, idx 0..5) / шёл -> идти (прошедшее, 6..9); -1 — нет */
static int virr_rev(const char *w, char *lem)
{
    char e[300];
    for (int i = 0; VIRR[i]; i++) {
        utf8_to_codes(VIRR[i], e, sizeof e);
        for (char *z = e; *z; z++) *z = up2low[(u8)*z];   /* ё -> е, как во входе */
        char *p = e, *q = e;
        while (*q && *q != '|') q++;
        int ll = q - p;
        for (int f = 0; *q; f++) {
            char *a = q + 1, *z = a;
            while (*z && *z != '|') z++;
            if ((int)(z - a) == (int)strlen(w) && !memcmp(a, w, z - a)) { memcpy(lem, e, ll); lem[ll] = 0; return f; }
            q = z;
        }
    }
    return -1;
}
static int noun_irr_rev(const char *w, char *lem)   /* друзья -> друг */
{
    static const char *const irr[][2] = { { "дома", "дом" }, { "города", "город" }, { "леса", "лес" }, { "глаза", "глаз" }, { "друзья", "друг" },
        { "братья", "брат" }, { "стулья", "стул" }, { "листья", "лист" }, { "сыновья", "сын" }, { "цвета", "цвет" }, { "поезда", "поезд" },
        { "учителя", "учитель" }, { "острова", "остров" }, { "звёзды", "звезда" }, { "звезды", "звезда" }, { "дни", "день" }, { "отцы", "отец" },
        { "друзей", "друг" }, { "друзьям", "друг" }, { "друзьями", "друг" }, { "людей", "человек" }, { "детей", "ребёнок" }, { 0, 0 } };
    for (int i = 0; irr[i][0]; i++) if (eqr(w, irr[i][0])) { cpy(lem, R(irr[i][1]), 64); return 1; }
    return 0;
}

/* ================= английские формы ================= */
static const char *const EIRR[] = {
    "be was been", "be were been", "have had had", "do did done", "go went gone", "come came come", "see saw seen", "say said said",
    "tell told told", "know knew known", "think thought thought", "make made made", "take took taken", "give gave given", "get got got",
    "eat ate eaten", "drink drank drunk", "write wrote written", "read read read", "run ran run", "sit sat sat", "stand stood stood",
    "sleep slept slept", "find found found", "buy bought bought", "bring brought brought", "begin began begun", "speak spoke spoken",
    "break broke broken", "choose chose chosen", "drive drove driven", "ride rode ridden", "fall fell fallen", "feel felt felt",
    "keep kept kept", "leave left left", "meet met met", "pay paid paid", "put put put", "sell sold sold", "send sent sent",
    "spend spent spent", "teach taught taught", "win won won", "wear wore worn", "build built built", "catch caught caught",
    "fight fought fought", "hear heard heard", "hold held held", "lose lost lost", "fly flew flown", "draw drew drawn", "sing sang sung",
    "swim swam swum", "become became become", "forget forgot forgotten", "grow grew grown", "hide hid hidden", "let let let",
    "mean meant meant", "shake shook shaken", "shoot shot shot", "show showed shown", "steal stole stolen", "throw threw thrown",
    "understand understood understood", "wake woke woken", "can could could", "will would would", "lie lay lain", "cut cut cut",
    "hit hit hit", "set set set", "light lit lit", "lead led led", "feed fed fed", "bite bit bitten", "blow blew blown", "dig dug dug", 0 };
static int en_irr_base(const char *w, char *base)    /* went -> go; 1 — нашли */
{
    for (int i = 0; EIRR[i]; i++) {
        char a[24], b[24], c[24];
        const char *p = EIRR[i];
        int k = 0;
        while (*p && *p != ' ') a[k++] = *p++; a[k] = 0; p++;
        k = 0; while (*p && *p != ' ') b[k++] = *p++; b[k] = 0; p++;
        k = 0; while (*p) c[k++] = *p++; c[k] = 0;
        if ((!strcmp(w, b) || !strcmp(w, c)) && strcmp(w, a)) { cpy(base, a, 64); return 1; }
    }
    return 0;
}
static void en_past(const char *v, char *o)
{
    for (int i = 0; EIRR[i]; i++) {
        int l = 0;
        while (EIRR[i][l] != ' ') l++;
        if ((int)strlen(v) == l && !memcmp(EIRR[i], v, l)) {
            if (!strcmp(v, "be")) { cpy(o, "was", 64); return; }
            const char *p = EIRR[i] + l + 1; int k = 0;
            while (*p && *p != ' ') o[k++] = *p++;
            o[k] = 0; return;
        }
    }
    int n = strlen(v);
    static const char *const dbl[] = { "stop", "plan", "drop", "shop", "chat", "hop", "jog", "hug", "rob", "beg", "nod", "skip", "step", "clap", "grab", "trip", "prefer", "rub", 0 };
    cpy(o, v, 64);
    if (en_eq(v, dbl) >= 0) { o[n] = v[n - 1]; o[n + 1] = 0; app(o, "ed", 64); }
    else if (n && v[n - 1] == 'e') app(o, "d", 64);
    else if (n > 1 && v[n - 1] == 'y' && !strchr("aeiou", v[n - 2])) { o[n - 1] = 0; app(o, "ied", 64); }
    else app(o, "ed", 64);
}
static void en_s3(const char *v, char *o)
{
    int n = strlen(v);
    cpy(o, v, 64);
    if (!strcmp(v, "have")) { cpy(o, "has", 64); return; }
    if (!strcmp(v, "be")) { cpy(o, "is", 64); return; }
    if (!strcmp(v, "can") || !strcmp(v, "must") || !strcmp(v, "will") || !strcmp(v, "may") || !strcmp(v, "should")) return;
    if (ends_en(v, "s") || ends_en(v, "x") || ends_en(v, "z") || ends_en(v, "ch") || ends_en(v, "sh") || ends_en(v, "o")) app(o, "es", 64);
    else if (n > 1 && v[n - 1] == 'y' && !strchr("aeiou", v[n - 2])) { o[n - 1] = 0; app(o, "ies", 64); }
    else app(o, "s", 64);
}
static void en_plural(const char *v, char *o)
{
    static const char *const irr[][2] = { { "child", "children" }, { "person", "people" }, { "man", "men" }, { "woman", "women" }, { "mouse", "mice" },
        { "foot", "feet" }, { "tooth", "teeth" }, { "fish", "fish" }, { "sheep", "sheep" }, { "leaf", "leaves" }, { "knife", "knives" },
        { "wife", "wives" }, { "life", "lives" }, { "wolf", "wolves" }, { "half", "halves" }, { "shelf", "shelves" }, { "money", "money" }, { 0, 0 } };
    for (int i = 0; irr[i][0]; i++) if (!strcmp(v, irr[i][0])) { cpy(o, irr[i][1], 64); return; }
    int n = strlen(v);
    cpy(o, v, 64);
    if (ends_en(v, "s") || ends_en(v, "x") || ends_en(v, "z") || ends_en(v, "ch") || ends_en(v, "sh")) app(o, "es", 64);
    else if (n > 1 && v[n - 1] == 'y' && !strchr("aeiou", v[n - 2])) { o[n - 1] = 0; app(o, "ies", 64); }
    else app(o, "s", 64);
}

/* ================= разбор и сборка ================= */
enum { P_OTHER, P_NOUN, P_VERB, P_ADJ, P_PRON, P_PREP, P_DET, P_MODAL, P_NOT, P_AND, P_SKIP, P_NAME };
#define NTK 200
struct tk {
    int s, e;                   /* слова в in[]: от начала первого до конца последнего */
    char w[64];                 /* как написано (маленькими), первое слово */
    char lem[64];               /* словарная форма */
    char tr[96];                /* перевод (первый вариант) */
    char out[128];              /* что выведем */
    int pos, known, past, plural, s3, inf, ing, cs, gen, person, obj, after_prep, brk, notpast, mkind, phrase, num, fut;
    const char *dl;             /* строка словаря: все варианты */
};
static struct tk T_[NTK];
static int ntk;

static void first_variant(const char *t, char *o)
{
    int l = 0;
    while (t[l] && t[l] != '\n' && t[l] != ',' && l < 94) { o[l] = t[l]; l++; }
    o[l] = 0;
    if (!memcmp(o, "to ", 3)) memmove(o, o + 3, strlen(o + 3) + 1);   /* "to go" -> go */
}

/* разбить текст на слова и найти каждое в словаре (фразы — сначала) */
static void lookup_all(void)
{
    int ws[NTK], we[NTK], nw = 0;
    for (int i = 0; in[i] && nw < NTK; ) {
        if (!word_ch((u8)in[i])) { i++; continue; }
        ws[nw] = i;
        while (in[i] && (word_ch((u8)in[i]) || (in[i] == '-' && word_ch((u8)in[i + 1])))) i++;
        we[nw++] = i;
    }
    ntk = 0;
    int first = 1, pos = 0;
    for (int k = 0; k < nw && ntk < NTK; ) {
        struct tk *t = &T_[ntk];
        memset(t, 0, sizeof *t);
        for (int q = pos; q < ws[k]; q++) if (in[q] == '.' || in[q] == '!' || in[q] == '?' || in[q] == '\n' || in[q] == ';') { first = 1; t->brk = 1; }
        for (int q = pos; q < ws[k]; q++) if (in[q] == ',') t->brk = t->brk ? t->brk : 2;
        if (!ntk) t->brk = 1;
        t->s = ws[k];
        lowcopy(t->w, in + ws[k], we[k] - ws[k], 64);
        if (!first && is_up((u8)in[ws[k]]) && !(we[k] - ws[k] == 1 && in[ws[k]] == 'I')) {   /* имя */
            t->pos = P_NAME; t->e = we[k]; pos = we[k]; k++; ntk++; continue;
        }
        first = 0;
        const char *d = 0;
        int used = 1;
        char key[200], base[64];
        for (int len = 3; len >= 2 && !d; len--) {     /* фразы */
            if (k + len > nw) continue;
            int kl = 0, ok = 1;
            for (int j = k; j < k + len && ok; j++) {
                if (j > k) { for (int q = we[j - 1]; q < ws[j]; q++) if (in[q] != ' ') ok = 0; key[kl++] = ' '; }
                for (int q = ws[j]; q < we[j] && kl < 190; q++) key[kl++] = up2low[(u8)in[q]];
            }
            key[kl] = 0;
            if (!ok) continue;
            if ((d = find(ru_in, key))) { used = len; t->phrase = 1; cpy(t->lem, key, 64); }
            else if (!ru_in && len == 2) {              /* looked at -> look at */
                char b0[64], rest[140];
                int sp = 0; while (key[sp] && key[sp] != ' ') sp++;
                memcpy(b0, key, sp); b0[sp] = 0;
                cpy(rest, key + sp, 140);
                char bb[64];
                int p = en_irr_base(b0, bb);
                if (!p) { fcut = 0; const char *x = find_form(0, b0, bb); p = x && fcut; }
                if (p) { char k2[200]; cpy(k2, bb, 200); app(k2, rest, 200); if ((d = find(0, k2))) { used = 2; t->phrase = 1; cpy(t->lem, k2, 64); t->past = !ends_en(b0, "s") && strcmp(b0, bb) != 0; t->s3 = ends_en(b0, "s"); } }
            }
        }
        if (!d) {
            fcut = 0;
            if (!ru_in && en_irr_base(t->w, base)) { d = find(0, base); t->past = 1; cpy(t->lem, base, 64); }
            if (!d && ru_in) {                          /* иду, хочу, шёл, были; друзья */
                int f = virr_rev(t->w, base);
                if (f >= 0 && (d = find(1, base))) { cpy(t->lem, base, 64); t->mkind = 100 + f; }
                else if (noun_irr_rev(t->w, base) && (d = find(1, base))) { cpy(t->lem, base, 64); t->plural = 2; }
                else d = 0;
            }
            if (!d) { d = find_form(ru_in, t->w, base); if (d) cpy(t->lem, base, 64); }
            if (!ru_in && d) {
                if (fcut == 1) t->plural = 1;             /* cats; у глагола — likes (решим потом) */
                if (fcut == 2) t->past = 1;
                if (fcut == 3) t->ing = 1;
            }
        } else if (t->phrase && !ru_in) {
            int sp = 0; while (t->w[sp] && t->w[sp] != ' ') sp++;
        }
        if (d) {
            t->known = 1;
            t->dl = d;
            if (d[0] == '-' && (d[1] == '\n' || !d[1])) t->pos = P_SKIP;
            first_variant(d, t->tr);
            if (ntk == 0 && k + used >= nw) {           /* одно слово — все варианты */
                int l = 0;
                while (d[l] && d[l] != '\n' && l < 190) { alts[l] = d[l]; l++; }
                alts[l] = 0;
            }
        }
        t->e = we[k + used - 1];
        pos = t->e;
        k += used;
        ntk++;
    }
}

/* выбрать из строки словаря вариант-глагол (want=1) или не глагол (0) */
static int pick_variant(const char *dl, int want, char *o)
{
    if (!dl) return 0;
    for (const char *p = dl; *p && *p != '\n'; ) {
        char v[96];
        int l = 0;
        while (p[l] && p[l] != ',' && p[l] != '\n' && l < 94) { v[l] = p[l]; l++; }
        v[l] = 0;
        char f[96]; int k = 0; while (v[k] && v[k] != ' ') { f[k] = v[k]; k++; } f[k] = 0;
        if (ru_verb(f) == want && (want || !ru_adj(f))) { cpy(o, v, 96); return 1; }
        p += l;
        while (*p == ',' || *p == ' ') p++;
    }
    return 0;
}
static int en_num(const char *w)
{
    static const char *const n[] = { "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "eleven", "twelve", 0 };
    int i = en_eq(w, n);
    if (i >= 0) return i;
    if (w[0] >= '0' && w[0] <= '9') { int v = 0; for (const char *p = w; *p >= '0' && *p <= '9'; p++) v = v * 10 + *p - '0'; return v; }
    return -1;
}
static const char *const PF[][2] = { { "go", "пойти" }, { "come", "прийти" }, { "give", "дать" }, { "take", "взять" }, { "open", "открыть" },
    { "close", "закрыть" }, { "say", "сказать" }, { "tell", "рассказать" }, { "find", "найти" }, { "buy", "купить" }, { "write", "написать" },
    { "make", "сделать" }, { "do", "сделать" }, { "begin", "начать" }, { "start", "начать" }, { "understand", "понять" }, { "see", "увидеть" },
    { "eat", "съесть" }, { "drink", "выпить" }, { "build", "построить" }, { "draw", "нарисовать" }, { "send", "отправить" }, { "leave", "уйти" },
    { "forget", "забыть" }, { "decide", "решить" }, { "learn", "выучить" }, { "finish", "закончить" }, { "win", "выиграть" }, { "lose", "проиграть" },
    { "break", "сломать" }, { "catch", "поймать" }, { "meet", "встретить" }, { "call", "позвонить" }, { "ask", "спросить" }, { "answer", "ответить" },
    { "help", "помочь" }, { "get", "получить" }, { "put", "положить" }, { "become", "стать" }, { "read", "прочитать" }, { 0, 0 } };
static const char *perfective(const char *en)
{
    char eb[64]; cpy(eb, en, 64);
    for (int q = 0; eb[q]; q++) if (eb[q] == ' ') { eb[q] = 0; break; }
    for (int q = 0; PF[q][0]; q++) if (!strcmp(eb, PF[q][0])) return R(PF[q][1]);
    return 0;
}

/* ---------- английский -> русский ---------- */
static void en_to_ru(void)
{
    static const char *const subj[] = { "i", "you", "he", "she", "it", "we", "they", 0 };
    static const char *const subj_ru[] = { "я", "ты", "он", "она", "это", "мы", "они" };
    static const int subj_p[] = { 1, 2, 3, 3, 3, 1, 3 }, subj_pl[] = { 0, 0, 0, 0, 0, 1, 1 }, subj_g[] = { 0, 0, 0, 1, 2, 0, 0 };
    static const char *const objp[] = { "me", "him", "her", "us", "them", 0 };
    static const char *const objp_ru[] = { "я", "он", "она", "мы", "они" };
    static const char *const preps[] = { "in", "on", "at", "to", "into", "onto", "with", "from", "for", "without", "about", "under", "over",
        "above", "after", "before", "behind", "near", "by", "of", "between", "through", "across", "around", "until", "till", "inside", 0 };
    static const char *const preps_ru[] = { "в", "на", "в", "в", "в", "на", "с", "из", "для", "без", "о", "под", "над", "над", "после",
        "перед", "за", "около", "у", "", "между", "через", "через", "вокруг", "до", "до", "внутри" };
    static const int preps_c[] = { PRE, PRE, PRE, ACC, ACC, ACC, INS, GEN, GEN, GEN, PRE, INS, INS, INS, GEN, INS, INS, GEN, GEN, GEN,
        INS, ACC, ACC, GEN, GEN, GEN, GEN };
    static const char *const advs[] = { "well", "fast", "hard", "late", "early", "here", "there", "now", "today", "tomorrow", "yesterday",
        "often", "always", "never", "again", "also", "too", "very", "much", "soon", "still", "already", "together", "away", "back", "home",
        "then", "maybe", "really", "just", "only", "even", "please", "yes", "no", "not", "so", "why", "how", "where", "when", "what", "who", 0 };
    /* модальные: базовая форма -> слово по-русски, вид: 1 спрягается, 2 нужно, 3 должен, 4 будущее (быть) */
    static const char *const modal[] = { "want", "can", "could", "must", "should", "will", "like", "love", "need", "try", "start", "begin",
        "want to", "like to", "love to", "need to", "have to", "has to", "going to", "try to", "let's", "would", "wants to", "likes to", "needs to", 0 };
    static const char *const modal_ru[] = { "хотеть", "мочь", "мочь", "должен", "должен", "быть", "любить", "любить", "нужно", "пытаться",
        "начинать", "начинать", "хотеть", "любить", "любить", "нужно", "должен", "должен", "собираться", "пытаться", "давай", "бы", "хотеть", "любить", "нужно" };
    static const int modal_k[] = { 1, 1, 1, 3, 3, 4, 1, 1, 2, 1, 1, 1, 1, 1, 1, 2, 3, 3, 1, 1, 5, 5, 1, 1, 2 };
    /* 1. часть речи */
    for (int i = 0; i < ntk; i++) {
        struct tk *t = &T_[i];
        if (t->pos == P_NAME || t->pos == P_SKIP) continue;
        int j;
        const char *key = t->phrase ? t->lem : t->w;
        char basew[64];
        cpy(basew, t->lem[0] ? t->lem : t->w, 64);
        if ((j = en_eq(t->w, subj)) >= 0 && !t->phrase) { t->pos = P_PRON; cpy(t->lem, R(subj_ru[j]), 64); t->person = subj_p[j]; t->plural = subj_pl[j]; t->gen = subj_g[j]; continue; }
        if ((j = en_eq(t->w, objp)) >= 0 && !t->phrase) { t->pos = P_PRON; t->obj = 1; cpy(t->lem, R(objp_ru[j]), 64); t->person = 3; continue; }
        if ((j = en_eq(key, modal)) >= 0 || (j = en_eq(basew, modal)) >= 0) {
            t->pos = P_MODAL; t->mkind = modal_k[j]; cpy(t->lem, R(modal_ru[j]), 64);
            if (!strcmp(t->w, "could") || !strcmp(t->w, "would")) t->past = t->mkind != 5;
            if (!strcmp(key, "has to") || !strcmp(t->w, "had")) t->s3 = 1;
            continue;
        }
        if (!strcmp(t->w, "had") && i + 1 < ntk && !strcmp(T_[i + 1].w, "to")) { t->pos = P_MODAL; t->mkind = 3; t->past = 1; cpy(t->lem, R("должен"), 64); continue; }
        if ((j = en_eq(t->w, preps)) >= 0 && !t->phrase) { t->pos = preps_ru[j][0] ? P_PREP : P_SKIP; cpy(t->lem, R(preps_ru[j]), 64); t->cs = preps_c[j]; continue; }
        if (!strcmp(t->w, "not") || !strcmp(t->w, "don't") || !strcmp(t->w, "doesn't") || !strcmp(t->w, "never")) { t->pos = P_NOT; cpy(t->out, R(!strcmp(t->w, "never") ? "никогда не" : "не"), 128); continue; }
        if (!strcmp(t->w, "didn't")) { t->pos = P_NOT; t->notpast = 1; cpy(t->out, R("не"), 128); continue; }
        if (!strcmp(t->w, "and") || !strcmp(t->w, "or") || !strcmp(t->w, "but")) { t->pos = P_AND; continue; }
        if ((!strcmp(t->w, "do") || !strcmp(t->w, "does") || !strcmp(t->w, "did")) && (t->brk == 1 || (i + 1 < ntk && (T_[i + 1].pos == P_NOT || !strcmp(T_[i + 1].w, "not") || !strcmp(T_[i + 1].w, "n't"))))) {
            t->pos = P_SKIP;
            if (!strcmp(t->w, "did")) for (int q = i + 1; q < ntk && q < i + 4; q++) T_[q].notpast = 1;
            continue;
        }
        if ((t->num = en_num(t->w)) >= 0 && !t->phrase) { t->pos = P_OTHER; t->num += 1; continue; } else t->num = 0;
        if (!t->known) continue;
        if (en_eq(t->w, advs) >= 0 || (ends_en(t->w, "ly") && !ru_verb(t->tr))) continue;
        if (is_det(t->tr)) { t->pos = P_DET; continue; }
        if (ru_fixed(t->tr)) continue;
        int prev_np = i > 0 && (T_[i - 1].pos == P_DET || T_[i - 1].pos == P_ADJ || !strcmp(T_[i - 1].w, "the") || !strcmp(T_[i - 1].w, "a") || !strcmp(T_[i - 1].w, "an")
                                || !strcmp(T_[i - 1].w, "his") || !strcmp(T_[i - 1].w, "her") || !strcmp(T_[i - 1].w, "their") || !strcmp(T_[i - 1].w, "its"));
        char firstw[96];
        int sp = 0; while (t->tr[sp] && t->tr[sp] != ' ') sp++;
        memcpy(firstw, t->tr, sp); firstw[sp] = 0;
        int prev_subj = i > 0 && ((T_[i - 1].pos == P_PRON && !T_[i - 1].obj) || T_[i - 1].pos == P_NOT || T_[i - 1].pos == P_MODAL || T_[i - 1].pos == P_NAME
                        || !strcmp(T_[i - 1].w, "to") || (T_[i - 1].pos == P_SKIP && i > 1 && T_[i - 2].pos == P_PRON));
        int verb_ctx = !prev_np && (t->ing || t->past || prev_subj);
        if (!verb_ctx && !prev_np && i > 0 && (T_[i - 1].pos == P_NOUN || T_[i - 1].pos == P_PRON) && ends_en(t->w, "s") && !t->phrase) verb_ctx = 2;   /* sister writes */
        if (verb_ctx == 2 || (verb_ctx && t->plural)) {  /* writes -> write */
            char b2[64]; cpy(b2, t->w, 64); int n2 = strlen(b2);
            if (ends_en(b2, "ies")) { b2[n2 - 3] = 0; app(b2, "y", 64); } else if (ends_en(b2, "es") && find(0, b2) == 0) b2[n2 - 2] = 0; else b2[n2 - 1] = 0;
            const char *d2 = find(0, b2); char v[96];
            if (!d2 && n2 > 2) { cpy(b2, t->w, 64); b2[n2 - 1] = 0; d2 = find(0, b2); }
            if (d2 && pick_variant(d2, 1, v)) { cpy(t->tr, v, 96); cpy(t->lem, b2, 64); t->dl = d2; t->plural = 0; t->s3 = 1; }
        }
        sp = 0; while (t->tr[sp] && t->tr[sp] != ' ') sp++;
        memcpy(firstw, t->tr, sp); firstw[sp] = 0;
        if (verb_ctx && !ru_verb(firstw)) { char v[96]; if (pick_variant(t->dl, 1, v)) { cpy(t->tr, v, 96); sp = 0; while (t->tr[sp] && t->tr[sp] != ' ') sp++; memcpy(firstw, t->tr, sp); firstw[sp] = 0; } }
        if (prev_np && ru_verb(firstw)) { char v[96]; if (pick_variant(t->dl, 0, v)) { cpy(t->tr, v, 96); sp = 0; while (t->tr[sp] && t->tr[sp] != ' ') sp++; memcpy(firstw, t->tr, sp); firstw[sp] = 0; } }
        if (ru_verb(firstw) && !prev_np) { t->pos = P_VERB; if (t->plural) { t->plural = 0; t->s3 = 1; } continue; }
        if (ru_adj(firstw) && !strchr(t->tr, ' ')) { t->pos = P_ADJ; t->plural = 0; continue; }
        if (is_cyr((u8)t->tr[0]) && !strchr(t->tr, ' ')) { t->pos = P_NOUN; t->gen = noun_gender(t->tr); if (plural_only(t->tr)) t->plural = 1; continue; }
    }
    /* 2. "to" + глагол, "her" + существительное */
    for (int i = 0; i < ntk; i++) {
        struct tk *t = &T_[i];
        if (!strcmp(t->w, "to") && t->pos == P_PREP && i + 1 < ntk && (T_[i + 1].pos == P_VERB || T_[i + 1].pos == P_MODAL)) { t->pos = P_SKIP; T_[i + 1].inf = 1; }
        if (t->pos == P_NOT && t->notpast) for (int q = i + 1; q < ntk && q < i + 3; q++) T_[q].notpast = 1;
        if (t->pos == P_PRON && t->obj && eqr(t->lem, "она") && i + 1 < ntk && (T_[i + 1].pos == P_NOUN || T_[i + 1].pos == P_ADJ)) { t->pos = P_OTHER; cpy(t->out, R("её"), 128); }
    }
    /* вопрос: "Can you help me?" -> "Ты можешь помочь мне?" — подлежащее вперёд */
    for (int i = 0; i + 1 < ntk; i++)
        if (T_[i].brk == 1 && T_[i].pos == P_MODAL && T_[i + 1].pos == P_PRON && !T_[i + 1].obj) {
            struct tk a = T_[i], b = T_[i + 1];
            int as = a.s, ae = a.e, bs = b.s, be = b.e;
            T_[i] = b; T_[i + 1] = a;
            T_[i].s = as; T_[i].e = ae; T_[i + 1].s = bs; T_[i + 1].e = be;
            T_[i].brk = 1; T_[i + 1].brk = 0;
        }
    /* will + законченное действие: "will go" -> "пойдём" */
    for (int i = 0; i + 1 < ntk; i++)
        if (T_[i].pos == P_MODAL && T_[i].mkind == 4) {
            int k = i + 1;
            while (k < ntk && T_[k].pos == P_NOT) k++;
            if (k < ntk && T_[k].pos == P_VERB && perfective(T_[k].lem[0] ? T_[k].lem : T_[k].w)) { T_[i].pos = P_SKIP; T_[k].fut = 1; }
        }
    /* 3. согласование */
    int sp_ = 3, spl = 0, sg = 0, have_subj = 0, verb_seen = 0, pend = NOM, from_prep = 0, inf_next = 0, last_np = NOM, subj_i = -1, have_mode = 0, need_i = -1;
    for (int i = 0; i < ntk; i++) {
        struct tk *t = &T_[i];
        if (t->brk == 1) { sp_ = 3; spl = 0; sg = 0; have_subj = 0; verb_seen = 0; pend = NOM; from_prep = 0; inf_next = 0; subj_i = -1; have_mode = 0; need_i = -1; }
        switch (t->pos) {
        case P_PREP: {
            pend = t->cs; from_prep = 1; cpy(t->out, t->lem, 128);
            if (!strcmp(t->w, "to") && verb_seen) {     /* gave the book to his sister -> сестре */
                int k = i + 1;
                while (k < ntk && (T_[k].pos == P_DET || T_[k].pos == P_ADJ || T_[k].pos == P_SKIP || !strcmp(T_[k].w, "his") || !strcmp(T_[k].w, "her") || !strcmp(T_[k].w, "their") || !strcmp(T_[k].w, "its"))) k++;
                if (k < ntk && ((T_[k].pos == P_NOUN && animate(T_[k].tr)) || T_[k].pos == P_PRON || T_[k].pos == P_NAME))
                    { pend = DAT; from_prep = 0; t->out[0] = 0; t->pos = P_SKIP; verb_seen = 1; }
            }
            continue; }
        case P_NOT: case P_SKIP: case P_NAME: continue;
        case P_AND: cpy(t->out, R(!strcmp(t->w, "and") ? "и" : !strcmp(t->w, "or") ? "или" : "но"), 128);
            if (i + 1 < ntk && T_[i + 1].pos != P_VERB && T_[i + 1].pos != P_MODAL && T_[i + 1].pos != P_NOT) { pend = last_np; from_prep = last_np != NOM && pend != ACC ? 1 : from_prep; }
            continue;
        case P_MODAL: {
            int past = t->past || t->notpast;
            if (t->mkind == 2) {                       /* мне нужно */
                if (subj_i >= 0 && T_[subj_i].pos == P_PRON) pron_form(T_[subj_i].lem, DAT, 0, T_[subj_i].out);
                cpy(t->out, R(past ? "нужно было" : "нужно"), 128);
            } else if (t->mkind == 3) {
                static const char *const dl[] = { "должен", "должна", "должно", "должны" };
                cpy(t->out, R(dl[spl ? 3 : sg]), 128);
                if (past) app(t->out, R(spl ? " были" : sg == 1 ? " была" : sg == 2 ? " было" : " был"), 128);
            } else if (t->mkind == 4) verb_present(R("быть"), (spl ? 3 : 0) + sp_ - 1, t->out);
            else if (t->mkind == 5) cpy(t->out, t->lem, 128);
            else if (past) verb_past(t->lem, sg, spl, t->out);
            else verb_present(t->lem, (spl ? 3 : 0) + sp_ - 1, t->out);
            inf_next = 1; verb_seen = 1; pend = t->mkind == 2 ? NOM : ACC; from_prep = 0;
            if (t->mkind == 2) { have_mode = 1; need_i = past ? -1 : i; }
            continue; }
        case P_VERB: {
            char first[96], rest[96];
            int k = 0; while (t->tr[k] && t->tr[k] != ' ') { first[k] = t->tr[k]; k++; } first[k] = 0;
            cpy(rest, t->tr + k, 96);
            if (eqr(first, "иметь") && subj_i >= 0 && T_[subj_i].pos == P_PRON && !inf_next) {   /* у меня есть */
                char g[96], u[128];
                pron_form(T_[subj_i].lem, GEN, 1, g);
                cpy(u, R("у "), 128); app(u, g, 128);
                cpy(T_[subj_i].out, u, 128);
                cpy(t->out, R(t->past || t->notpast ? "было" : "есть"), 128);
                have_mode = 1; verb_seen = 1; pend = NOM; from_prep = 0;
                continue;
            }
            if ((t->past || t->notpast) && !inf_next) {    /* went -> пошёл, gave -> дал: законченное действие */
                static const char *const pf[][2] = { { "go", "пойти" }, { "come", "прийти" }, { "give", "дать" }, { "take", "взять" }, { "open", "открыть" },
                    { "close", "закрыть" }, { "say", "сказать" }, { "tell", "рассказать" }, { "find", "найти" }, { "buy", "купить" }, { "write", "написать" },
                    { "make", "сделать" }, { "do", "сделать" }, { "begin", "начать" }, { "start", "начать" }, { "understand", "понять" }, { "see", "увидеть" },
                    { "eat", "съесть" }, { "drink", "выпить" }, { "build", "построить" }, { "draw", "нарисовать" }, { "send", "отправить" }, { "leave", "уйти" },
                    { "forget", "забыть" }, { "decide", "решить" }, { "learn", "выучить" }, { "finish", "закончить" }, { "win", "выиграть" }, { "lose", "проиграть" },
                    { "break", "сломать" }, { "catch", "поймать" }, { "meet", "встретить" }, { "call", "позвонить" }, { "ask", "спросить" }, { "answer", "ответить" },
                    { "help", "помочь" }, { "get", "получить" }, { "put", "положить" }, { "become", "стать" }, { 0, 0 } };
                char eb[64]; cpy(eb, t->lem[0] ? t->lem : t->w, 64);
                for (int q = 0; eb[q]; q++) if (eb[q] == ' ') { eb[q] = 0; break; }
                for (int q = 0; pf[q][0]; q++) if (!strcmp(eb, pf[q][0])) { cpy(first, R(pf[q][1]), 96); break; }
            }
            if (t->fut) { cpy(first, perfective(t->lem[0] ? t->lem : t->w), 96); verb_present(first, (spl ? 3 : 0) + sp_ - 1, t->out); app(t->out, rest, 128); inf_next = 0; verb_seen = 1; pend = ACC; from_prep = 0; continue; }
            if (inf_next && i > 0 && T_[i - 1].pos == P_MODAL && T_[i - 1].mkind == 1 && eqr(T_[i - 1].lem, "мочь") && perfective(t->lem[0] ? t->lem : t->w))
                cpy(first, perfective(t->lem[0] ? t->lem : t->w), 96);   /* можешь помочь */
            if (inf_next || !have_subj) cpy(t->out, first, 128);
            else if (t->past || t->notpast) verb_past(first, sg, spl, t->out);
            else verb_present(first, (spl ? 3 : 0) + sp_ - 1, t->out);
            app(t->out, rest, 128);
            if (eqr(first, "быть") && !inf_next && !t->past && !t->notpast) t->out[0] = 0;
            {   static const char *const dat_v[] = { "помогать", "помочь", "звонить", "позвонить", "отвечать", "ответить", "верить", "мешать", "советовать", "обещать", "давать", "дать", "говорить", "сказать", 0 };
                pend = in_list(first, dat_v) && !rest[0] ? (eqr(first, "давать") || eqr(first, "дать") || eqr(first, "говорить") || eqr(first, "сказать") ? ACC : DAT) : ACC; }
            inf_next = 0; verb_seen = 1; from_prep = rest[0] ? 1 : 0;
            continue; }
        case P_PRON: {
            if (t->obj || verb_seen || from_prep || pend != NOM) {
                int c = pend == NOM ? ACC : pend;
                if (have_mode) c = NOM;
                pron_form(t->lem, c, from_prep, t->out);
                if (from_prep && i > 0 && eqr(T_[i - 1].out, "с") && endr(t->out, "мной")) cpy(T_[i - 1].out, R("со"), 128);
                last_np = c; pend = verb_seen && !from_prep ? NOM : NOM; from_prep = 0;
            } else {
                cpy(t->out, t->lem, 128);
                sp_ = t->person; spl = t->plural; sg = t->gen; have_subj = 1; subj_i = i;
            }
            continue; }
        case P_DET: case P_ADJ: case P_NOUN: {
            int j = i;                                   /* группа: определения + существительное */
            while (j < ntk && (T_[j].pos == P_DET || T_[j].pos == P_ADJ || T_[j].pos == P_SKIP || (T_[j].pos == P_OTHER && j > i && 0))) {
                if (T_[j].pos == P_NOUN) break;
                j++;
            }
            int head = j < ntk && T_[j].pos == P_NOUN ? j : -1;
            int c = (from_prep || verb_seen) ? pend : NOM;
            int num = 0;
            for (int q = i - 1; q >= 0 && q >= i - 2; q--) if (T_[q].num) { num = T_[q].num - 1; break; }
            if (have_mode) c = NOM;
            int g, pl, an;
            if (head >= 0) { g = T_[head].gen; pl = T_[head].plural; an = animate(T_[head].tr); }
            else { g = sg; pl = spl; an = 0; if (!from_prep) c = NOM; }   /* "погода хорошая" — по подлежащему */
            int end = head >= 0 ? head : j - 1;
            if (have_mode && need_i >= 0 && head >= 0) {    /* мне нужна вода, нужен стол */
                static const char *const nd[] = { "нужен", "нужна", "нужно", "нужны" };
                cpy(T_[need_i].out, R(nd[pl ? 3 : g]), 128); need_i = -1;
            }
            int nc = c, npl = pl, ac = c, apl = pl;
            if (head >= 0 && num >= 2 && (c == NOM || c == ACC)) {   /* два кота, пять котов */
                int last = num % 10, teen = num % 100 >= 11 && num % 100 <= 14;
                if (last == 1 && !teen) { npl = 0; apl = 0; }
                else if (last >= 2 && last <= 4 && !teen) { nc = GEN; npl = 0; ac = GEN; apl = 1; }
                else { nc = GEN; npl = 1; ac = GEN; apl = 1; }
                for (int q = i - 1; q >= 0 && q >= i - 2; q--) if (T_[q].num) {
                    if (num == 2 && g == 1) cpy(T_[q].out, R("две"), 128);
                    if (num == 1) cpy(T_[q].out, R(g == 1 ? "одна" : g == 2 ? "одно" : "один"), 128);
                    break;
                }
            } else if (head >= 0 && num == 1) {
                for (int q = i - 1; q >= 0 && q >= i - 2; q--) if (T_[q].num) { cpy(T_[q].out, R(g == 1 ? "одна" : g == 2 ? "одно" : "один"), 128); break; }
                npl = apl = 0;
            }
            for (int q = i; q <= end; q++) {
                struct tk *u = &T_[q];
                if (u->pos == P_DET) { if (!det_form(u->tr, g, apl, ac, an, u->out)) cpy(u->out, u->tr, 128); }
                else if (u->pos == P_ADJ) adj_form(u->tr, g, apl, ac, an, u->out);
                else if (u->pos == P_NOUN) noun_form(u->tr, g, npl, nc, u->out);
            }
            if (head >= 0 && c == NOM && !verb_seen && !have_subj && !from_prep) { sp_ = 3; spl = pl; sg = g; have_subj = 1; subj_i = head; }
            last_np = c;
            from_prep = 0; pend = NOM;
            i = end;
            continue; }
        default: continue;
        }
    }
}

/* ---------- русский -> английский ---------- */
static void ru_to_en(void)
{
    static const char *const preps[] = { "в", "во", "на", "с", "со", "из", "к", "ко", "от", "до", "для", "без", "о", "об", "про", "под", "над",
        "у", "за", "по", "после", "перед", "через", "между", "около", 0 };
    static const char *const subj[] = { "я", "ты", "он", "она", "оно", "мы", "вы", "они", "это", 0 };
    static const int subj_p[] = { 1, 2, 3, 3, 3, 1, 2, 3, 3 }, subj_pl[] = { 0, 0, 0, 0, 0, 1, 1, 1, 0 };
    static const char *const dets[] = { "мой", "моя", "моё", "мое", "мои", "твой", "твоя", "твоё", "твое", "твои", "наш", "наша", "наше", "наши",
        "ваш", "ваша", "ваше", "ваши", "его", "её", "ее", "их", "этот", "эта", "эти", "свой", "своя", "своё", "свое", "свои",
        "мою", "твою", "свою", "нашу", "вашу", "эту", "моего", "твоего", "своего", "нашего", "вашего", "этого", "моей", "твоей", "своей", "нашей",
        "вашей", "этой", "моём", "моем", "твоём", "твоем", "своём", "своем", "нашем", "вашем", "этом", "моих", "твоих", "своих", "наших", "ваших",
        "этих", "моим", "твоим", "своим", "нашим", "вашим", "этим", "моему", "твоему", "своему", "нашему", "вашему", "этому", 0 };
    static const char *const want_to[] = { "хотеть", "любить", "начинать", "начать", "пытаться", "нравиться", "собираться", "надо", "нужно", "решить",
        "забыть", "учиться", "бояться", 0 };
    static const char *const bare[] = { "мочь", "уметь", "должен", "должна", "должны", "давай", 0 };
    /* 1. части речи */
    for (int i = 0; i < ntk; i++) {
        struct tk *t = &T_[i];
        if (t->pos == P_NAME || t->pos == P_SKIP || t->phrase) continue;
        if (in_list(t->w, preps)) { t->pos = P_PREP; continue; }
        if (eqr(t->w, "не")) { t->pos = P_NOT; continue; }
        if (eqr(t->w, "и") || eqr(t->w, "а") || eqr(t->w, "но") || eqr(t->w, "или")) { t->pos = P_AND; continue; }
        int j;
        for (j = 0; subj[j]; j++) if (eqr(t->w, subj[j])) break;
        if (subj[j]) { t->pos = P_PRON; t->person = subj_p[j]; t->plural = subj_pl[j]; continue; }
        if (in_list(t->w, dets)) { t->pos = P_DET; continue; }
        if (!t->known || ru_fixed(t->w)) continue;
        if (is_det(t->lem)) { t->pos = P_DET; continue; }
        if (ru_verb(t->lem)) {
            t->pos = P_VERB;
            const char *w = t->w;
            if (t->mkind >= 100) { int f = t->mkind - 100; t->mkind = 0; if (f >= 6) t->past = 1; else if (f == 2) t->s3 = 1; continue; }
            if (!strcmp(w, t->lem)) t->inf = 1;
            else if (endr(w, "л") || endr(w, "ла") || endr(w, "ло") || endr(w, "ли") || endr(w, "лся") || endr(w, "лась") || endr(w, "лось") || endr(w, "лись")) t->past = 1;
            else if (endr(w, "ет") || endr(w, "ёт") || endr(w, "ит") || endr(w, "ется") || endr(w, "ётся") || endr(w, "ится") || eqr(w, "ест") || eqr(w, "даст")) t->s3 = 1;
            continue;
        }
        if (ru_adj(t->lem)) { t->pos = P_ADJ; continue; }
        if (is_cyr((u8)t->lem[0])) {
            t->pos = P_NOUN;
            const char *w = t->w, *l = t->lem;
            static const char *const gen_p[] = { "из", "от", "до", "для", "без", "у", "около", "после", "с", "со", 0 };
            int pb = i > 0 && T_[i - 1].pos == P_PREP ? i - 1 : i > 1 && (T_[i - 1].pos == P_ADJ || T_[i - 1].pos == P_DET) && T_[i - 2].pos == P_PREP ? i - 2 : -1;
            int prep_before = pb >= 0 && in_list(T_[pb].w, gen_p);
            int adj_pl = i > 0 && (T_[i - 1].pos == P_ADJ || T_[i - 1].pos == P_DET) && (endr(T_[i - 1].w, "ые") || endr(T_[i - 1].w, "ие") || endr(T_[i - 1].w, "ых") || endr(T_[i - 1].w, "их") || endr(T_[i - 1].w, "и"));
            if (strcmp(w, l)) {
                if (endr(w, "ами") || endr(w, "ями") || endr(w, "ах") || endr(w, "ях") || ((endr(w, "ов") || endr(w, "ев")) && !endr(l, "ов"))) t->plural = 1;
                else if (!prep_before && ((endr(w, "ы") && !endr(l, "ы")) || (endr(w, "и") && !endr(l, "и") && !endr(l, "ь")) || (endr(w, "ья")))) t->plural = 1;
                else if (!prep_before && (endr(l, "о") || endr(l, "е")) && (endr(w, "а") || endr(w, "я"))) t->plural = 1;
                else if (!prep_before && endr(l, "ь") && endr(w, "и")) t->plural = 1;
                t->cs = endr(w, "у") || endr(w, "ю") ? ACC : (endr(w, "е") || endr(w, "и")) ? PRE : (endr(w, "ом") || endr(w, "ем") || endr(w, "ой") || endr(w, "ей") || endr(w, "ами") || endr(w, "ями")) ? INS : GEN;
            } else t->cs = NOM;
            if (adj_pl && strcmp(w, l)) t->plural = 1;
            if (t->plural && (endr(w, "ы") || endr(w, "и")) && pb >= 0 && !prep_before) t->cs = ACC;
            if (pb < 0 && i > 0 && (T_[i - 1].pos == P_VERB || T_[i - 1].pos == P_NOUN) && (endr(l, "а") || endr(l, "я")) && endr(w, "е")) t->mkind = 77;   /* кому: маме */
            if (plural_only(l) || t->plural == 2) { t->plural = 1; if (t->cs == 0 && strcmp(w, l)) t->cs = NOM; }
        }
    }
    /* 2. сборка */
    int sp_ = 3, spl = 0;
    for (int i = 0; i < ntk; i++) {
        struct tk *t = &T_[i];
        if (t->brk == 1) { sp_ = 3; spl = 0; }
        if (t->pos == P_NAME || t->pos == P_SKIP) continue;
        if (!t->known) continue;                       /* не знаем — выведем как написано */
        if (t->phrase) { cpy(t->out, t->tr, 128); continue; }
        cpy(t->out, t->tr, 128);
        switch (t->pos) {
        case P_PRON: sp_ = t->person; spl = t->plural; break;
        case P_PREP: {
            int k = i + 1;
            while (k < ntk && (T_[k].pos == P_ADJ || T_[k].pos == P_DET)) k++;
            int acc = k < ntk && T_[k].pos == P_NOUN && (T_[k].cs == ACC || T_[k].cs == NOM);
            int ins = k < ntk && T_[k].pos == P_NOUN && T_[k].cs == INS;
            if (eqr(t->w, "в") || eqr(t->w, "во")) cpy(t->out, acc ? "to" : "in", 128);
            else if (eqr(t->w, "на")) cpy(t->out, acc && k > 0 && i > 0 && T_[i - 1].pos == P_VERB ? "to" : "on", 128);
            else if (eqr(t->w, "с") || eqr(t->w, "со")) cpy(t->out, ins || !(k < ntk && T_[k].pos == P_NOUN) ? "with" : "from", 128);
            if ((eqr(t->w, "в") || eqr(t->w, "во")) && i > 0 && T_[i - 1].pos == P_VERB && eqr(T_[i - 1].lem, "играть") && acc) cpy(t->out, "", 128);   /* играть в футбол */
            break; }
        case P_NOT: {
            int k = i + 1;
            if (k < ntk && T_[k].pos == P_VERB && !T_[k].inf) {
                if (T_[k].past) { cpy(t->out, "didn't", 128); T_[k].past = 0; T_[k].notpast = 1; }
                else if (T_[k].s3 || (sp_ == 3 && !spl)) { cpy(t->out, "doesn't", 128); T_[k].s3 = 0; T_[k].notpast = 1; }
                else cpy(t->out, "don't", 128);
                if (eqr(T_[k].lem, "мочь")) cpy(t->out, "", 128);
            } else cpy(t->out, "not", 128);
            break; }
        case P_VERB: {
            char first[64], rest[96], o[96];
            int k = 0; while (t->tr[k] && t->tr[k] != ' ' && k < 63) { first[k] = t->tr[k]; k++; } first[k] = 0;
            cpy(rest, t->tr + k, 96);
            int p = i - 1;
            while (p >= 0 && (T_[p].pos == P_NOT || T_[p].pos == P_OTHER) && !T_[p].brk) p--;
            if (t->inf) {
                if (eqr(t->lem, "есть") && p >= 0 && (T_[p].pos == P_VERB || in_list(T_[p].w, want_to) || in_list(T_[p].lem, want_to))) cpy(first, "eat", 64);
                int to = p >= 0 && (in_list(T_[p].lem, want_to) || in_list(T_[p].w, want_to)) && !in_list(T_[p].lem, bare);
                if (eqr(t->lem, "мочь") && !strcmp(first, "can")) cpy(first, "be able to", 64);
                cpy(o, to ? "to " : "", 96); app(o, first, 96);
            } else if (t->past) {
                if (eqr(t->lem, "мочь")) cpy(o, "could", 96);
                else en_past(first, o);
                if (!strcmp(first, "be")) cpy(o, spl || sp_ == 2 ? "were" : "was", 96);
            } else if (t->s3 && !t->notpast) en_s3(first, o);
            else cpy(o, first, 96);
            app(o, rest, 96);
            cpy(t->out, o, 128);
            break; }
        case P_NOUN: if (t->mkind == 77) { char o[128]; cpy(o, "to ", 128); app(o, t->tr, 128); cpy(t->out, o, 128); }
            if (t->plural) {
            char lastw[64], o[96];
            int l = strlen(t->tr), b = l;
            while (b > 0 && t->tr[b - 1] != ' ') b--;
            cpy(lastw, t->tr + b, 64);
            en_plural(lastw, o);
            memcpy(t->out, t->tr, b); t->out[b] = 0; app(t->out, o, 128);
        } break;
        default: break;
        }
    }
    /* 3. артикли: a/an — "у меня есть кошка", "читает интересную книгу"; the — после предлога */
    for (int i = 0; i < ntk; i++) {
        struct tk *t = &T_[i];
        if (t->pos != P_NOUN || t->plural || !t->known || t->phrase || t->mkind == 77) continue;
        static const char *const none[] = { "mom", "dad", "mother", "father", "water", "milk", "bread", "money", "music", "time", "love", "food", "snow",
            "rain", "juice", "tea", "coffee", "information", "homework", "football", "soccer", "chess", "home", "school", "work", "bed", "breakfast",
            "lunch", "dinner", "grandma", "grandpa", "god", "russian", "english", "math", "history", "help", "fun", "news", "advice", "sleep", 0 };
        char low[64]; cpy(low, t->out[0] == 1 ? t->tr : t->out, 64);
        for (int q = 0; low[q]; q++) if (low[q] >= 'A' && low[q] <= 'Z') low[q] += 32;
        for (int q = 0; low[q]; q++) if (low[q] == ' ') { low[q] = 0; break; }
        int b = i;
        while (b > 0 && (T_[b - 1].pos == P_ADJ || !T_[b - 1].known) && T_[b - 1].pos != P_NAME && !T_[b].brk) b--;
        if (b > 0 && (T_[b - 1].pos == P_DET || T_[b - 1].pos == P_NAME) && !T_[b].brk) continue;
        int after_prep = b > 0 && T_[b - 1].pos == P_PREP && !T_[b].brk;
        int start = 1;
        for (int q = b - 1; q >= 0; q--) { if ((T_[q].pos != P_OTHER && T_[q].pos != P_AND) || T_[q].phrase) start = 0; if (T_[q].brk == 1 || !start) break; }
        if (T_[b].brk == 1) start = 1;
        const char *art;
        if (en_eq(low, none) >= 0) { if (!strcmp(low, "weather") && start) art = "the"; else continue; }
        else if (after_prep) { if (T_[b - 1].out[0] == 0) continue; art = "the"; }
        else if (start) art = "the";
        else art = "a";
        struct tk *f = &T_[b];
        char cur[128]; cpy(cur, f->out[0] == 1 && !f->out[1] ? f->tr : f->out, 128);
        if (!strcmp(art, "a") && strchr("aeiou", cur[0])) art = "an";
        char o[128]; cpy(o, art, 128); app(o, " ", 128); app(o, cur, 128); cpy(f->out, o, 128);
    }
    /* 4. am / is / are: "я студент", "погода хорошая" */
    for (int i = 0; i < ntk; i++) {
        struct tk *t = &T_[i];
        int subj_ok = t->pos == P_PRON || (t->pos == P_NOUN && t->cs == NOM);
        if (!subj_ok) continue;
        int k = i + 1, neg = 0;
        if (k < ntk && T_[k].pos == P_NOT && !T_[k].brk) { neg = k; k++; }
        if (k >= ntk || T_[k].brk) continue;
        int pred = T_[k].pos == P_ADJ || T_[k].pos == P_DET || (t->pos == P_PRON && T_[k].pos == P_NOUN);
        if (!pred) continue;
        if (t->pos == P_NOUN && T_[k].pos != P_ADJ) continue;
        int verb = 0;
        for (int q = k; q < ntk && !(q > k && T_[q].brk); q++) if (T_[q].pos == P_VERB || T_[q].pos == P_MODAL) verb = 1;
        if (verb) continue;
        int p = t->pos == P_PRON ? t->person : 3, pl = t->plural;
        const char *be = p == 1 && !pl ? "am" : (pl || p == 2) ? "are" : "is";
        app(t->out, " ", 128); app(t->out, be, 128);
        if (neg) cpy(T_[neg].out, "not", 128);
        if (T_[k].pos == P_NOUN && !T_[k].plural && t->pos == P_PRON && memcmp(T_[k].out, "a ", 2) && memcmp(T_[k].out, "an ", 3)) { char o[128]; cpy(o, strchr("aeiou", T_[k].out[0]) ? "an " : "a ", 128); app(o, T_[k].out, 128); cpy(T_[k].out, o, 128); }
    }
}

/* ---------- собрать текст ---------- */
static void translate(void)
{
    alts[0] = 0;
    out[0] = 0;
    if (!in[0]) return;
    if (!dict_load()) return;
    ru_in = 0;
    for (const u8 *p = (const u8 *)in; *p; p++) if (is_cyr(*p)) { ru_in = 1; break; }
    lookup_all();
    for (int i = 0; i < ntk; i++) { T_[i].out[0] = 1; T_[i].out[1] = 0; }   /* 1 — "ещё не задано" */
    if (ru_in) ru_to_en(); else en_to_ru();
    char *o = out;
    int pos = 0, cap = 1;
    for (int i = 0; i < ntk; i++) {
        struct tk *t = &T_[i];
        for (int q = pos; q < t->s; q++) if (in[q] == '.' || in[q] == '!' || in[q] == '?' || in[q] == '\n') cap = 1;
        put(&o, in + pos, t->s - pos, 0);
        pos = t->e;
        const char *w;
        if (t->pos == P_NAME) {
            if (ru_in) translit(&o, in + t->s, t->e - t->s); else put(&o, in + t->s, t->e - t->s, 0);
            cap = 0; continue;
        }
        if (t->pos == P_SKIP) w = "";
        else if (t->out[0] == 1 && !t->out[1]) w = t->known ? t->tr : 0;
        else w = t->out;
        if (!w) { put(&o, in + t->s, t->e - t->s, cap && 0); cap = 0; continue; }   /* не знаем — как есть */
        if (!*w) { if (o > out && o[-1] == ' ') o--; continue; }
        put(&o, w, strlen(w), cap);
        cap = 0;
    }
    put(&o, in + pos, strlen(in + pos), 0);
    *o = 0;
    char *s = out;
    while (*s == ' ') s++;
    if (s != out) memmove(out, s, strlen(s) + 1);
    for (char *p = out; *p; p++) if (p[0] == ' ' && p[1] == ' ') { memmove(p, p + 1, strlen(p)); p--; }   /* двойные пробелы */
    for (char *p = out; *p; p++) if (p[0] == ' ' && (p[1] == ',' || p[1] == '.' || p[1] == '!' || p[1] == '?')) { memmove(p, p + 1, strlen(p)); p--; }
}
