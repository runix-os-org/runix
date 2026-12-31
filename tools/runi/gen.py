#!/usr/bin/env python3
"""gen.py — обучающие фразы для Руни (ассистент Runix).

Пишет data.txt ("номер<TAB>фраза") и ../../runi_ids.inc (enum желаний для runi.c).
Фразы — из шаблонов: разные слова, вежливость, обращение "Руни", опечатки.
"""
import random, sys, os, re
from more import MORE, UNK_RU, UNK_EN, WORDS_RU, WORDS_EN
random.seed(7)

APPS_RU = ["пейнт", "рисовалку", "paint", "блокнот", "калькулятор", "калькулятор", "файлы", "проводник", "браузер", "интернет",
           "терминал", "консоль", "настройки", "календарь", "часы", "почту", "плеер", "музыку", "видео", "таблицу", "погоду",
           "магазин", "диспетчер задач", "монитор", "командир", "корзину", "читалку", "просмотр картинок", "пиртьюб", "композитор",
           "word", "excel", "wifi", "вайфай", "системную информацию", "заставку", "рекорды", "notepad", "chrome", "хром"]
APPS_EN = ["paint", "notepad", "calculator", "calc", "files", "file manager", "browser", "the internet", "terminal", "console",
           "settings", "calendar", "clock", "mail", "email", "player", "music player", "video player", "spreadsheet", "table",
           "weather", "store", "app store", "task manager", "monitor", "commander", "trash", "reader", "image viewer", "peertube",
           "composer", "wifi", "system info", "screen saver", "records", "chrome", "web"]
GAMES_RU = ["змейку", "тетрис", "шахматы", "сапёра", "2048", "танки", "гонки", "пинг понг", "шашки", "пасьянс", "лабиринт",
            "арканоид", "морской бой", "сокобан", "крестики нолики", "кротов", "захватчиков", "прыжки", "блоки", "doom", "дум", "квейк"]
GAMES_EN = ["snake", "tetris", "chess", "mines", "minesweeper", "2048", "tanks", "race", "pong", "checkers", "solitaire",
            "maze", "arkanoid", "battleship", "sokoban", "tic tac toe", "moles", "invaders", "jump", "blocks", "doom", "quake"]
FILES = ["реферат", "сочинение", "презентация", "отчёт", "фото", "report", "notes.txt", "заметки", "домашка", "music.mp3", "кот.png", "план", "список покупок", "letter",
         "doc", "readme", "song", "игра", "диплом", "budget.xlsx", "photo.jpg", "резюме", "рецепт"]

# желание -> (русские шаблоны, английские шаблоны). {app} {game} {file} {expr} — места для слов
I = {}
def intent(name, ru, en): I[name] = (ru, en)

intent("unknown",
 ["какой сегодня курс биткоина в 2030", "почему небо голубое", "сколько лет луне", "расскажи про динозавров", "кто выиграл чемпионат мира",
  "напиши сочинение про лето", "переведи на китайский", "купи мне пиццу", "закажи такси", "позвони маме", "что такое любовь",
  "какой рост у жирафа", "асдфг", "фыва олдж", "ываыва", "ну и что", "капибара", "банан", "синий трактор едет", "когда будет лето",
  "сколько звёзд на небе", "где мои ключи", "кто сильнее кит или слон", "напиши код на питоне", "сделай домашку по алгебре",
  "сыграй на гитаре", "погладь кота", "свари кофе", "как зовут президента марса", "ыыы", "ааа", "хм",
  "как приготовить борщ", "как сварить пельмени", "как стать космонавтом", "как построить дом", "как научиться плавать",
  "где находится австралия", "где живут пингвины", "кто такой наполеон", "кто такой пушкин", "что такое квантовая физика",
  "сколько весит слон", "почему кошки мурлычут", "как зовут мою собаку", "напиши письмо бабушке", "какого цвета марс"],
 ["what is the meaning of life", "order a pizza", "call my mom", "why is the sky blue", "write an essay about summer",
  "who won the world cup", "translate to chinese", "asdf", "qwerty uiop", "banana", "the blue tractor", "where are my keys",
  "how tall is a giraffe", "book a flight", "cook dinner", "hmm", "lol", "xyz", "do my homework", "buy shoes"])
intent("greeting",
 ["привет", "здравствуй", "приветик", "хай", "добрый день", "доброе утро", "добрый вечер", "здорово", "салют", "алло", "эй", "йо",
  "привет руни", "здравствуйте"],
 ["hi", "hello", "hey", "good morning", "good evening", "hi there", "yo", "hello runi", "hey runi", "greetings"])
intent("thanks",
 ["спасибо", "спасибо большое", "благодарю", "спс", "пасиб", "молодец", "круто спасибо", "отлично", "супер", "класс", "ты лучший"],
 ["thanks", "thank you", "thx", "great job", "awesome", "nice", "cool thanks", "well done", "you are the best"])
intent("who",
 ["кто ты", "ты кто", "как тебя зовут", "что ты такое", "ты робот", "ты нейросеть", "кто тебя сделал", "откуда ты", "представься"],
 ["who are you", "what are you", "what is your name", "are you a robot", "who made you", "introduce yourself", "are you ai"])
intent("howareyou",
 ["как дела", "как ты", "как жизнь", "как поживаешь", "что делаешь", "как настроение", "всё хорошо"],
 ["how are you", "how is it going", "what are you doing", "how do you feel", "whats up"])
intent("help",
 ["что ты умеешь", "помощь", "помоги", "что ты можешь", "какие команды", "справка", "что можно сказать", "чем ты поможешь",
  "как тобой пользоваться", "список команд"],
 ["help", "what can you do", "help me", "commands", "how to use you", "what can i say", "show help"])
intent("open",
 ["открой {app}", "запусти {app}", "включи {app}", "покажи {app}", "хочу {app}", "открыть {app}", "запустить {app}", "давай {app}",
  "мне нужен {app}", "можешь открыть {app}", "открой программу {app}", "запусти приложение {app}", "{app} открой", "открой мне {app}",
  "где {app}", "перейди в {app}", "зайди в {app}"],
 ["open {app}", "launch {app}", "start {app}", "run {app}", "show {app}", "show me {app}", "i want {app}", "open the {app}",
  "can you open {app}", "go to {app}", "{app} please", "bring up {app}"])
intent("game",
 ["поиграть", "хочу поиграть", "давай поиграем", "запусти игру", "сыграем в {game}", "поиграть в {game}", "хочу играть в {game}",
  "давай в {game}", "включи игру {game}", "открой игру {game}", "мне скучно", "во что поиграть", "игру", "поиграем в {game}",
  "сыграть в {game}", "хочу в {game}"],
 ["play a game", "lets play", "i want to play", "play {game}", "lets play {game}", "start game {game}", "i am bored",
  "game please", "open game {game}", "play some {game}"])
intent("time",
 ["который час", "сколько времени", "время", "сколько сейчас времени", "скажи время", "какое время", "сейчас сколько", "часы показывают",
  "сколько на часах", "подскажи время"],
 ["what time is it", "time", "tell me the time", "current time", "what is the time", "time please", "whats the time"])
intent("date",
 ["какое сегодня число", "какой сегодня день", "дата", "какая дата", "сегодняшняя дата", "какой день недели", "какое число",
  "какой месяц", "какой год"],
 ["what is the date", "date", "what day is it", "todays date", "what day is today", "which month is it", "what year is it"])
intent("weather",
 ["погода", "какая погода", "что с погодой", "холодно на улице", "будет дождь", "сколько градусов", "прогноз погоды",
  "какая погода завтра", "нужен зонт", "тепло ли сегодня", "погода на улице"],
 ["weather", "what is the weather", "is it cold", "will it rain", "forecast", "how many degrees outside", "do i need an umbrella",
  "weather today"])
intent("dark_on",
 ["тёмная тема", "включи тёмную тему", "сделай темно", "ночной режим", "тёмные окна", "включи тёмный режим", "глаза болят",
  "сделай тёмные окна", "тёмный режим", "слишком ярко"],
 ["dark mode", "dark theme", "turn on dark mode", "night mode", "make it dark", "dark windows", "too bright"])
intent("dark_off",
 ["светлая тема", "выключи тёмную тему", "сделай светло", "дневной режим", "светлые окна", "выключи тёмный режим", "убери тёмную тему",
  "светлый режим", "слишком темно"],
 ["light mode", "light theme", "turn off dark mode", "day mode", "make it light", "light windows", "too dark"])
intent("shutdown",
 ["выключи компьютер", "выключись", "выключение", "выключи систему", "заверши работу", "пора спать выключай", "выруби комп",
  "отключи компьютер", "завершение работы", "выключи пк"],
 ["shut down", "shutdown", "turn off the computer", "power off", "switch off", "turn off", "shut down the pc"])
intent("reboot",
 ["перезагрузи", "перезагрузка", "перезагрузи компьютер", "перезапусти систему", "перезагрузись", "рестарт", "перезапуск",
  "перезагрузи пк"],
 ["reboot", "restart", "restart the computer", "reboot the system", "reset the pc"])
intent("lock",
 ["заблокируй", "заблокируй экран", "блокировка", "закрой экран паролем", "я отойду", "блокировка экрана", "запри компьютер"],
 ["lock", "lock the screen", "lock screen", "lock the computer", "i am going away"])
intent("shot",
 ["скриншот", "сделай скриншот", "снимок экрана", "сфоткай экран", "скрин", "сохрани экран", "сделай снимок экрана"],
 ["screenshot", "take a screenshot", "screen shot", "capture the screen", "save the screen"])
intent("sound_on",
 ["включи звук", "звук включи", "верни звук", "сделай звук", "со звуком"],
 ["sound on", "unmute", "turn on sound", "turn the sound on", "enable sound"])
intent("sound_off",
 ["выключи звук", "без звука", "тише", "убери звук", "заглуши", "звук выключи", "отключи звук", "тишина"],
 ["sound off", "mute", "turn off sound", "be quiet", "silence", "disable sound"])
intent("bright_up",
 ["ярче", "сделай ярче", "прибавь яркость", "увеличь яркость", "яркость больше", "плохо видно"],
 ["brighter", "more brightness", "increase brightness", "brightness up", "make it brighter"])
intent("bright_down",
 ["темнее", "сделай темнее", "убавь яркость", "уменьши яркость", "яркость меньше", "экран слепит"],
 ["dimmer", "less brightness", "decrease brightness", "brightness down", "make it darker", "dim the screen"])
intent("memory",
 ["сколько памяти", "сколько оперативки", "память", "сколько свободно памяти", "оперативная память", "сколько озу"],
 ["how much memory", "memory", "ram", "free memory", "how much ram"])
intent("battery",
 ["заряд", "сколько заряда", "батарея", "сколько процентов батареи", "аккумулятор", "заряд батареи", "скоро сядет"],
 ["battery", "battery level", "how much battery", "charge", "is the battery low"])
intent("wifi",
 ["есть интернет", "подключен ли интернет", "вайфай работает", "статус wi-fi", "какая сеть", "интернет работает", "сеть", "мой ip"],
 ["is there internet", "am i online", "wifi status", "network status", "my ip", "is the internet working"])
intent("about",
 ["что за система", "о системе", "какая версия", "версия runix", "расскажи о системе", "что такое руникс", "информация о системе",
  "какой процессор", "характеристики компьютера"],
 ["about", "about the system", "what version", "runix version", "what is runix", "system info", "which processor", "computer specs"])
intent("calc",
 ["посчитай {expr}", "сколько будет {expr}", "{expr}", "вычисли {expr}", "реши {expr}", "сколько {expr}", "посчитай мне {expr}"],
 ["calculate {expr}", "what is {expr}", "{expr}", "compute {expr}", "how much is {expr}", "solve {expr}", "whats {expr}",
  "what's {expr}", "count {expr}", "{expr} equals", "tell me {expr}"])
intent("joke",
 ["расскажи шутку", "пошути", "анекдот", "рассмеши меня", "расскажи анекдот", "смешное", "шутка", "развесели меня"],
 ["tell me a joke", "joke", "make me laugh", "say something funny", "a joke please"])
intent("find",
 ["найди файл {file}", "найди {file}", "где файл {file}", "поиск {file}", "ищи {file}", "где лежит {file}", "найти {file}",
  "куда я сохранил {file}", "найди документ {file}", "где мой {file}", "где моя {file}", "где мои {file}",
  "покажи где {file}", "отыщи {file}"],
 ["find {file}", "find file {file}", "search {file}", "where is {file}", "look for {file}", "locate {file}", "find my {file}",
  "search for {file}", "where is my {file}", "find the file {file}", "where did i save {file}"])
intent("wallpaper",
 ["смени обои", "другие обои", "поменяй обои", "новые обои", "сменить фон", "другой фон", "поменяй картинку на столе", "обои"],
 ["change wallpaper", "next wallpaper", "new wallpaper", "change the background", "another background", "wallpaper"])
intent("theme",
 ["смени тему", "другая тема", "поменяй тему", "новая тема", "смени цвет окон", "другие цвета", "поменяй оформление"],
 ["change theme", "next theme", "another theme", "new colors", "change the colors", "change the look"])
intent("trash",
 ["очисти корзину", "пустая корзина", "удали всё из корзины", "вычисти корзину", "освободи корзину"],
 ["empty the trash", "empty trash", "clear the trash", "clean the bin"])
intent("backup",
 ["сделай резервную копию", "резервная копия", "бэкап", "сохрани все файлы", "сделай бэкап", "сохрани копию"],
 ["backup", "make a backup", "back up my files", "save a copy of everything"])
intent("clear",
 ["очисти экран", "очисти терминал", "сотри всё на экране", "чистый экран"],
 ["clear the screen", "clear", "clean the screen", "clear terminal"])
intent("bye",
 ["пока", "до свидания", "увидимся", "выход", "хватит", "закончим", "всё пока", "стоп"],
 ["bye", "goodbye", "see you", "exit", "quit", "stop", "that is all"])

names = list(I)
FILL_RU = ["пожалуйста", "руни", "а", "ну", "слушай", "можешь", "быстро", "эй руни", "пж", "плиз", "давай", "срочно"]
FILL_EN = ["please", "runi", "hey runi", "now", "quickly", "can you", "ok", "pls"]
RU_A = "абвгдежзийклмнопрстуфхцчшщъыьэюя"

RU1 = "ноль один два три четыре пять шесть семь восемь девять десять одиннадцать двенадцать тринадцать четырнадцать пятнадцать шестнадцать семнадцать восемнадцать девятнадцать".split()
RU10 = "двадцать тридцать сорок пятьдесят шестьдесят семьдесят восемьдесят девяносто".split()
RU100 = "сто двести триста четыреста пятьсот шестьсот семьсот восемьсот девятьсот".split()
EN1 = "zero one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen seventeen eighteen nineteen".split()
EN10 = "twenty thirty forty fifty sixty seventy eighty ninety".split()
def numw(n, ru):
    """число словами"""
    o, t = (RU1, RU10) if ru else (EN1, EN10)
    if n >= 1000: return (("тысяча" if n < 2000 else numw(n // 1000, ru) + " тысяч") if ru else numw(n // 1000, ru) + " thousand") + (" " + numw(n % 1000, ru) if n % 1000 else "")
    if n >= 100: return (RU100[n // 100 - 1] if ru else EN1[n // 100] + " hundred") + (" " + numw(n % 100, ru) if n % 100 else "")
    if n >= 20: return t[n // 10 - 2] + (" " + o[n % 10] if n % 10 else "")
    return o[n]
def rnum(ru): return numw(random.choice([random.randint(0, 20), random.randint(1, 99), random.randint(1, 999), random.randint(1, 9) * 1000]), ru)

def expr(ru=True):
    if random.random() < 0.35:                          # (4.7) числа словами
        return rnum(ru) + (random.choice([" плюс ", " минус ", " умножить на ", " разделить на ", " поделить на "]) if ru else random.choice([" plus ", " minus ", " times ", " divided by "])) + rnum(ru)
    a, b = random.randint(1, 999), random.randint(1, 99)
    op = random.choice(["+", "-", "*", "/", " плюс ", " минус ", " умножить на ", " разделить на ", " plus ", " times ", " x "])
    return f"{a}{op}{b}"

def typo(s):
    if len(s) < 4 or random.random() < 0.55: return s
    l = list(s); i = random.randrange(len(l) - 1); k = random.random()
    if k < 0.3: del l[i]
    elif k < 0.55: l[i], l[i + 1] = l[i + 1], l[i]
    elif k < 0.8: l.insert(i, l[i])
    else: l[i] = random.choice(RU_A if 'Ѐ' <= l[i] <= 'ӿ' else "abcdefghijklmnopqrstuvwxyz")
    return "".join(l)

def rword(ru):
    """случайное "имя файла": сеть должна учить форму фразы, а не сами имена"""
    al = RU_A if ru and random.random() < 0.6 else "abcdefghijklmnopqrstuvwxyz"
    w = "".join(random.choice(al) for _ in range(random.randint(3, 9)))
    if random.random() < 0.3: w += random.choice([".txt", ".png", ".doc", ".mp3", ".bas", ".pdf"])
    return w

def opt(t):
    """[а|б|] -> один из вариантов"""
    t = re.sub(r"\[([^\]]*)\]", lambda m: random.choice(m.group(1).split("|")), t)
    return re.sub(r" +", " ", t).strip()

def is_ru(t): return bool(re.search("[а-яё]", t))
NEW = {n: ([t for t in v if is_ru(t)], [t for t in v if not is_ru(t)]) for n, v in MORE.items()}
NEW["unknown"] = (UNK_RU, UNK_EN)

def make(name, ru):
    new = NEW[name][0 if ru else 1]
    # (4.7) большая часть фраз — из more.py: они живее
    tpl = opt(random.choice(new)) if new and random.random() < 0.7 else random.choice(I[name][0 if ru else 1])
    while "{q}" in tpl: tpl = tpl.replace("{q}", random.choice(WORDS_RU if ru else WORDS_EN), 1)
    while "{n}" in tpl: tpl = tpl.replace("{n}", rnum(ru) if random.random() < 0.35 else str(random.randint(1, 999)), 1)
    tpl = tpl.replace("{w}", rword(ru))
    s = tpl.replace("{app}", random.choice(APPS_RU if ru else APPS_EN)).replace("{game}", random.choice(GAMES_RU if ru else GAMES_EN))
    s = s.replace("{file}", random.choice(FILES) if random.random() < 0.5 else rword(ru)).replace("{expr}", expr(ru))
    r = random.random()
    fill = FILL_RU if ru else FILL_EN
    if r < 0.2: s = random.choice(fill) + " " + s
    elif r < 0.35: s = s + " " + random.choice(fill)
    if random.random() < 0.3: s = s.capitalize()
    if random.random() < 0.2: s += random.choice(["?", "!", ".", "!!"])
    return typo(s)

per = int(sys.argv[1]) if len(sys.argv) > 1 else 2700
here = os.path.dirname(os.path.abspath(__file__))
norm = lambda t: re.sub(r"[^0-9a-zа-яё+*/ -]", "", t.lower()).strip()
# экзамены в обучение не попадают — иначе оценка была бы нечестной
EXAM = {norm(p) for f in ("exam.txt", "exam2.txt", "exam3.txt", "exam4.txt", "exam5.txt", "exam6.txt") if os.path.exists(os.path.join(here, f)) for l in open(os.path.join(here, f), encoding="utf-8") for p in l.strip().split("|")[1:]}
out = []
for k, n in enumerate(names):
    cnt = per * (4 if n == "unknown" else 2 if n in ("open", "calc", "find", "game") else 1)
    for j in range(cnt):
        p = make(n, j % 2 == 0)
        while norm(p) in EXAM: p = make(n, j % 2 == 0)
        out.append(f"{k}\t{p}")
random.shuffle(out)
open(os.path.join(here, "data.txt"), "w").write("\n".join(out) + "\n")
with open(os.path.join(here, "../../runi_ids.inc"), "w") as f:
    f.write("/* runi_ids.inc — желания Руни (делает tools/runi/gen.py, не править руками) */\n")
    f.write("enum { " + ", ".join("RI_" + n.upper() for n in names) + ", RI_COUNT };\n")
print(len(out), "phrases,", len(names), "intents")
