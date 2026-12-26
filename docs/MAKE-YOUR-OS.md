# Сделай свою ОС / Make your own OS

[English below](#english)

## По-русски

Runix можно взять как основу и собрать из него свою систему: со своим именем, цветами, логотипом и программами. Писать код не обязательно.

### 1. Возьмите исходники

Нажмите **Fork** вверху страницы репозитория: у вас появится своя копия. Потом скачайте её:

```
git clone https://github.com/ВАШЕ-ИМЯ/runix
cd runix
```

### 2. Придумайте систему

Откройте `distro.conf` в любом редакторе и поменяйте имя, автора и цвета:

```
NAME = MyOS
AUTHOR = Me
TITLE_COLOR = #7A2BD6
WALLPAPER = Saturn
WITHOUT = chess tanks
```

Готовые примеры лежат в папке `distros`.

### 3. Соберите

```
./make_os.sh
```

Готовые образы появятся в папке `out`: `.iso` для диска и виртуальной машины, `-usb.img` для флешки.
Какие программы нужны для сборки, написано в [README](../README.md#build--сборка).

**Нет Linux или Mac?** Пусть соберёт GitHub. В своей копии откройте вкладку **Actions**, разрешите запуск, выберите **Build** и нажмите **Run workflow**. Когда сборка закончится, образы будут внизу её страницы, в разделе Artifacts.

### 4. Запустите

```
./run.sh out/myos-64.iso
```

Или откройте `.iso` в VirtualBox. Запись на флешку стирает с неё всё, поэтому дважды проверьте, какой диск выбрали.

### Добавить своё

| Что | Куда |
|---|---|
| Обои | положите картинку, например `my/wall.jpg`, и напишите `WALLPAPER = my/wall.jpg` |
| Логотип | PNG, лучше квадратный: `LOGO = my/logo.png`. Он уменьшится до 32x32 |
| Файлы | `my/files/docs/hello.txt` станет в системе `/docs/hello.txt` |
| Программы на C | `my/prog/mygame.c` станет командой `mygame`. Образец: `prog/hello.c` |
| Поменять саму систему | правьте файлы `*.c`: рабочий стол в `desk.c`, команды в `shell.c` |

### Что надо знать

- **Место.** Вся система помещается на 1,44 МБ. Если сборка пишет «Нет места», уберите часть программ через `WITHOUT`.
- **JavaScript.** Модуль для него большой и может не поместиться на образ. Тогда браузер вашей системы показывает сайты без скриптов.
- **Ключ.** При первой сборке создаётся файл `keys/ИМЯ.pem`. Им подписаны ядро, программы и обновления вашей системы. Сделайте копию и никому не давайте. В git он не попадает.
- **Обновления.** Пока `UPDATE_URL` пустой, система ничего сама не скачивает и не превратится обратно в Runix. Свои обновления — это папки `update` и `update64` из `build-os/ИМЯ/repo`: положите их на свой сайт и впишите его адрес.
- **Магазин.** Программы из Магазина Runix ставятся и в вашей системе.
- **Лицензия.** Runix под GNU GPL v2. Если вы раздаёте свою систему, дайте и её исходники под той же лицензией. Строку «Based on Runix» в сведениях о системе оставьте.
- **Имя.** Назовите систему по-своему, а не «Runix»: так никто не перепутает её с настоящей.

Сделали? [Покажите нам](https://github.com/runix-os-org/runix/issues/new/choose)!

## English

You can take Runix as a base and build your own system from it: with your own name, colours, logo and programs. You do not have to write code.

### 1. Get the source

Press **Fork** at the top of the repository page to get your own copy. Then download it:

```
git clone https://github.com/YOUR-NAME/runix
cd runix
```

### 2. Design the system

Open `distro.conf` in any editor and change the name, author and colours. Ready examples are in the `distros` folder.

### 3. Build

```
./make_os.sh
```

The images appear in `out`: `.iso` for a CD or a virtual machine, `-usb.img` for a USB stick.
The tools you need are listed in the [README](../README.md#build--сборка).

**No Linux or Mac?** Let GitHub build it. In your copy open the **Actions** tab, allow workflows, choose **Build** and press **Run workflow**. When it finishes, the images are at the bottom of its page, under Artifacts.

### 4. Run

```
./run.sh out/myos-64.iso
```

Or open the `.iso` in VirtualBox. Writing to a USB stick erases everything on it, so check twice which disk you chose.

### Add your own things

| What | Where |
|---|---|
| Wallpaper | put a picture into `my/wall.jpg` and write `WALLPAPER = my/wall.jpg` |
| Logo | a PNG, best square: `LOGO = my/logo.png`. It is reduced to 32x32 |
| Files | `my/files/docs/hello.txt` becomes `/docs/hello.txt` in the system |
| Programs in C | `my/prog/mygame.c` becomes the command `mygame`. Example: `prog/hello.c` |
| The system itself | edit the `*.c` files: the desktop is `desk.c`, the commands are `shell.c` |

### Good to know

- **Space.** The whole system fits in 1.44 MB. If the build says "no room", leave some programs out with `WITHOUT`.
- **JavaScript.** Its module is big and may not fit on the image. Then the browser of your system shows sites without scripts.
- **Key.** The first build creates `keys/NAME.pem`. It signs the kernel, the programs and the updates of your system. Back it up and never share it. It is not added to git.
- **Updates.** While `UPDATE_URL` is empty, the system downloads nothing by itself and will not turn back into Runix. Your own updates are the folders `update` and `update64` in `build-os/NAME/repo`: put them on your site and write its address.
- **Store.** Programs from the Runix Store also install in your system.
- **Licence.** Runix is under GNU GPL v2. If you give your system to others, give its source under the same licence too. Keep the line "Based on Runix" in the system information.
- **Name.** Give the system its own name, not "Runix", so that nobody mistakes it for the original.

Done? [Show us](https://github.com/runix-os-org/runix/issues/new/choose)!
