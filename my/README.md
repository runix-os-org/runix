# Ваши файлы / Your files

- `files/` — всё отсюда попадёт в систему: `files/docs/hello.txt` станет `/docs/hello.txt`.
  Everything here is copied into the system.
- `prog/` — ваши программы на C: `prog/mygame.c` станет командой `mygame`. Образец: `../prog/hello.c`.
  Значок 16x16: `prog/icons/mygame.png`.
  Your programs in C. Example: `../prog/hello.c`. Icon: `prog/icons/mygame.png`.

Место небольшое: вся система помещается на 1,44 МБ. Не хватает — уберите лишние программы (`WITHOUT` в `distro.conf`).
Space is small: the whole system fits in 1.44 MB. If there is not enough, leave programs out (`WITHOUT`).
