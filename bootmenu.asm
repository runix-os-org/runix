; ============================================================
;  bootmenu.asm — (4.1) меню при включении компьютера, когда Runix
;  стоит рядом с другой системой (Windows, Linux).
;  Его кладёт в сектор 0 диска команда install (режим S). Таблица
;  разделов и подпись диска (байты 440..509) остаются прежними.
;
;    1 — Runix (по умолчанию, через 5 секунд)
;    2 — другая система: загружаем прежний код сектора 0 (его копию
;        install сохранил) — он сам найдёт активный раздел, как раньше.
;
;  Байты 432..435 — где сектор 0 Runix, 436..439 — где копия прежнего
;  сектора 0 (заполняет install).
; ============================================================
[bits 16]
[org 0x600]

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    cld
    mov si, 0x7C00              ; переехать в 0x600: на 0x7C00 потом ляжет выбранный сектор
    mov di, 0x600
    mov cx, 256
    rep movsw
    jmp 0:moved
moved:
    mov [drive], dl
    mov si, msg_menu
    call print
    mov bx, [0x46C]             ; таймер BIOS: 18.2 тика в секунду
    add bx, 91                  ; 5 секунд
.wait:
    mov ah, 1                   ; есть клавиша?
    int 0x16
    jnz .key
    cmp [0x46C], bx
    jb .wait
    jmp boot_runix
.key:
    xor ah, ah
    int 0x16
    cmp al, '2'
    je boot_other
    cmp al, '1'
    je boot_runix
    cmp al, 13
    je boot_runix
    jmp .wait

boot_runix:
    mov eax, [runix_lba]
    call read
    jmp go

boot_other:
    mov eax, [orig_lba]
    call read
    mov si, 0x600 + 446         ; прежнему коду — нынешняя таблица разделов (без неё он не найдёт систему)
    mov di, 0x7C00 + 446
    mov cx, 32
    rep movsw
go:
    mov dl, [drive]
    jmp 0:0x7C00

; прочитать сектор EAX в 0x7C00
read:
    mov [dap_lba], eax
    mov si, dap
    mov ah, 0x42
    mov dl, [drive]
    int 0x13
    jc .err
    cmp word [0x7DFE], 0xAA55
    jne .err
    ret
.err:
    mov si, msg_err
    call print
    jmp $

print:
    lodsb
    test al, al
    jz .done
    mov ah, 0x0E
    mov bx, 7
    int 0x10
    jmp print
.done:
    ret

drive   db 0x80
dap     db 16, 0
        dw 1, 0x7C00, 0
dap_lba dd 0, 0
msg_menu db 13, 10, 'RunixMenu', 13, 10, 13, 10
         db '  1 - Runix', 13, 10
         db '  2 - other system (Windows...)', 13, 10, 13, 10
         db 'Press 1 or 2 (Runix in 5 seconds)', 13, 10, 0
msg_err  db 'Boot menu: disk read error', 0

times 432 - ($ - $$) db 0
runix_lba dd 0
orig_lba  dd 0
times 510 - ($ - $$) db 0
dw 0xAA55
