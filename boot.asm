; ============================================================
;  Runix (ядро на C) — загрузчик, 512 байт.
;
;  1. Читает ядро с дискеты или жёсткого диска по адресу 0x10000.
;     Ядро лежит четырьмя кусками: секторы 400..699 (первые 150 КБ),
;     264..399 (ещё 68 КБ), 1..99 (ещё 49 КБ) и 101..263 (ещё 81 КБ,
;     раньше там была старая файловая система) — на дискете нет
;     свободного места подряд, а файлы (с сектора 700) двигать нельзя.
;  2. Спрашивает у BIOS, сколько памяти, и кладёт ответ по
;     адресу 0x500 (ядро потом его прочитает). Ещё копирует у BIOS
;     шрифт 8x8 по адресу 0x2000 — для букв в графическом режиме.
;  3. Включает линию A20 (без неё процессор "не видит" память
;     выше 1 МБ — наследство старых компьютеров).
;  4. Зовёт usb_live из ядра (флешка: система — в память).
;  5. Переходит в 32-битный защищённый режим и прыгает в ядро.
;
;  После шага 4 BIOS больше недоступен: дальше ядро само
;  управляет экраном, клавиатурой и остальным.
;
;  Сборка: nasm -f bin boot.asm -o boot.bin
; ============================================================

[bits 16]
[org 0x7C00]

KERNEL_LBA      equ 400     ; с какого сектора дискеты лежит ядро
PART1_SECTORS   equ 300     ; первый кусок: секторы 400..699
KERNEL_LBA2     equ 264     ; второй кусок: секторы 264..399
PART2_END       equ 436     ; второй кусок кончается на 436-м секторе ядра
PART3_END       equ 535     ; третий кусок (1..99) кончается на 535-м
KERNEL_SECTORS  equ 698     ; всего: 698 * 512 = 349 КБ
KERNEL_SEG      equ 0x1000  ; сегмент 0x1000 = адрес 0x10000
BOOT_INFO       equ 0x500   ; сюда кладём сведения для ядра:
                            ;   0x500 — номер загрузочного диска
                            ;   0x504 — КБ памяти выше 1 МБ

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    cld
    mov [boot_drive], dl
    mov [BOOT_INFO], dl

    mov si, msg_loading
    call print

    ; --- сколько памяти? (BIOS, int 0x15, функция 0xE801) ---
    mov dword [BOOT_INFO + 4], 0
    mov ax, 0xE801
    xor cx, cx
    xor dx, dx
    int 0x15
    jc .load
    jcxz .use_ax        ; некоторые BIOS отвечают в AX/BX, другие — в CX/DX
    mov ax, cx
    mov bx, dx
.use_ax:
    movzx eax, ax       ; КБ от 1 до 16 МБ
    movzx ebx, bx       ; блоки по 64 КБ выше 16 МБ
    shl ebx, 6
    add eax, ebx
    mov [BOOT_INFO + 4], eax

    ; --- читаем ядро: сектор i кладём по адресу 0x10000 + i*512 ---
.load:
    xor bp, bp          ; i = 0
.next:
    mov si, bp
    add si, KERNEL_LBA  ; SI = номер сектора на дискете
    cmp bp, PART1_SECTORS
    jb .part1
    sub si, KERNEL_LBA + PART1_SECTORS - KERNEL_LBA2   ; второй кусок
    cmp bp, PART2_END
    jb .part1
    mov si, bp
    sub si, PART2_END - 1                             ; третий кусок: сектора 1..99
    cmp bp, PART3_END
    jb .part1
    inc si                                            ; четвёртый: 101..263 (сектор 100 — настройки)
.part1:
    mov bx, bp
    shl bx, 5           ; i * 512 / 16 — сдвиг сегмента
    add bx, KERNEL_SEG
    mov es, bx
    xor bx, bx          ; ES:BX = куда читать
    mov di, 3           ; три попытки
.try:
    mov dl, [boot_drive]
    test dl, 0x80       ; жёсткий диск (0x80 и выше)?
    jz .floppy
    movzx eax, si       ; (4.1) рядом с другой системой Runix лежит не с начала диска:
    add eax, [part_base] ;  его сектор 0 — это part_base (обычно 0)
    mov [dap_lba], eax  ; жёсткий диск: "расширенное чтение" по номеру
    mov [dap_seg], es   ; сектора (функция 0x42), параметры — в dap
    push si
    mov si, dap
    mov ah, 0x42
    int 0x13
    pop si
    jmp .result
.floppy:
    mov ax, si
    call lba_to_chs
    mov dl, [boot_drive]
    mov ax, 0x0201
    int 0x13
.result:
    jnc .ok
    xor ax, ax          ; ошибка: сброс дисковода
    mov dl, [boot_drive]
    int 0x13
    dec di
    jnz .try
.bad:
    mov si, msg_error
    call print
    jmp $
.ok:
    inc bp
    cmp bp, KERNEL_SECTORS
    jb .next

    push word KERNEL_SEG ; (4.7) вместо ядра нули (стёрто)? — сказать, а не молча зависнуть
    pop es
    cmp byte [es:0], 0
    je .bad

    ; --- шрифт 8x8 (буквы 0..127) — BIOS говорит, где он: ES:BP ---
    mov ax, 0x1130
    mov bh, 3
    int 0x10
    push ds
    push es
    pop ds              ; DS:SI = шрифт BIOS
    mov si, bp
    xor ax, ax
    mov es, ax
    mov di, 0x2000      ; ES:DI = 0x2000
    mov cx, 1024        ; 128 букв * 8 байт
    rep movsb
    pop ds

    mov dx, 0x3F2       ; выключаем мотор дисковода (BIOS его
    mov al, 0x0C        ; больше не выключит — мы уходим от BIOS)
    out dx, al

    ; --- линия A20 (быстрый способ через порт 0x92) ---
    in al, 0x92
    or al, 2
    and al, 0xFE
    out 0x92, al

    call 0x1000:0x0008  ; ядро: "Runix на флешке"? — тогда вся система в память (entry.asm, usb_live)

    ; --- переход в защищённый режим ---
    cli                 ; прерываний пока нет: их настроит ядро
    xor ax, ax
    mov ds, ax
    lgdt [gdt_desc]     ; таблица сегментов (GDT)
    mov eax, cr0
    or eax, 1           ; бит 0 регистра CR0 — "защищённый режим"
    mov cr0, eax
    jmp 0x08:pm_start   ; дальний прыжок загружает 32-битный сегмент кода

; Номер сектора AX -> CH цилиндр, DH головка, CL сектор
lba_to_chs:
    xor dx, dx
    mov cx, 18
    div cx
    inc dl
    mov cl, dl
    xor dx, dx
    shr ax, 1           ; 2 головки: AX = цилиндр, остаток — головка
    adc dh, 0
    mov ch, al
    ret

print:
    lodsb
    or al, al
    jz .d
    mov ah, 0x0E
    xor bh, bh
    int 0x10
    jmp print
.d:
    ret

[bits 32]
pm_start:
    mov ax, 0x10        ; сегмент данных
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x90000
    jmp 0x08:0x10000    ; в ядро!

; ------------------------------------------------------------
;  GDT — таблица сегментов. Нам нужны два "плоских" сегмента
;  на всю память (0..4 ГБ): для кода (0x08) и для данных (0x10).
; ------------------------------------------------------------
gdt:
    dq 0                        ; нулевая запись (обязательная)
    dw 0xFFFF, 0x0000           ; код: предел 0xFFFFF, база 0
    db 0x00, 10011010b, 11001111b, 0x00
    dw 0xFFFF, 0x0000           ; данные: то же, но "данные"
    db 0x00, 10010010b, 11001111b, 0x00
gdt_desc:
    dw gdt_desc - gdt - 1       ; размер таблицы - 1
    dd gdt                      ; адрес таблицы

boot_drive  db 0
msg_loading db 'Loading Runix...', 13, 10, 0
msg_error   db 'Kernel read error!', 0

; Таблица для "расширенного чтения" с жёсткого диска
dap:        db 16, 0
            dw 1            ; один сектор
            dw 0            ; смещение буфера
dap_seg     dw 0            ; сегмент буфера
dap_lba     dd 0, 0         ; номер сектора

; (4.1) байты 436..439: где на диске начало Runix (заполняет install, если Runix стоит
; рядом с другой системой; 440..445 — подпись диска Windows, их не занимаем)
times 436 - ($ - $$) db 0
part_base   dd 0
; Байты 446..509 — таблица разделов (её заполняет install)
times 446 - ($ - $$) db 0
times 64 db 0
dw 0xAA55
