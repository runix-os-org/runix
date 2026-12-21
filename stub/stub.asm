;============================================================
;  stub/stub.asm — распаковщик ядра (Runix 2.7).
;  Загрузчики (boot.asm, efi/bootx64.asm) кладут его на 0x10000 и
;  прыгают сюда в 32-битном режиме. Он распаковывает настоящее ядро
;  (сжатое zlib, лежит сразу за ним) на адрес 1 МБ и прыгает туда.
;  Так ядро может быть больше 349 КБ, а на дискете занимает меньше.
;  С адреса 0x10008 — 16-битная часть "Runix на флешке" (её зовёт
;  boot.asm в реальном режиме): та же, что была в entry.asm.
;============================================================
[bits 32]
extern stub_unpack
extern __stub_bss_start, __stub_bss_end
section .stub_entry
global _start
_start:
    jmp near stub32
    times 8 - ($ - _start) db 0x90

[bits 16]
usb_live:
    push ds
    push es
    pushad
    mov ax, cs
    mov ds, ax                          ; наши данные — рядом с кодом
    xor ax, ax
    mov es, ax
    mov dword [es:0x508], 0
    mov dl, [es:0x500]                  ; номер загрузочного диска
    test dl, 0x80
    jz .cd                              ; дискета или CD (эмуляция дискеты) — см. .cd
    mov [lv_drive - _start], dl
    mov dword [lv_lba - _start], 0
    mov word [lv_cnt - _start], 1
    call .read                          ; сектор 0 (таблица разделов) -> 0x70000
    jc .done
    mov ax, 0x7000
    mov es, ax
    cmp byte [es:446 + 4], 0x7E         ; тип первого раздела
    jne .done
    xor ebp, ebp                        ; номер сектора
.chunk:
    mov dword [lv_lba - _start], ebp
    mov word [lv_cnt - _start], 32      ; по 32 сектора (16 КБ)
    call .read
    jc .done
    call .unreal
    mov esi, 0x70000
    mov edi, ebp
    shl edi, 9
    add edi, 0x3800000                  ; RAM-диск: 56 МБ + сектор * 512
    mov ecx, 32 * 512 / 4
.copy:
    mov eax, [fs:esi]
    mov [fs:edi], eax
    add esi, 4
    add edi, 4
    dec ecx
    jnz .copy
    add ebp, 32
    cmp ebp, 2880
    jb .chunk
    xor ax, ax
    mov es, ax
    mov dword [es:0x508], 'USBL'        ; ядру: система уже в памяти
    jmp .done
.cd:                                    ; (4.3) CD: BIOS "показывает" образ дискеты. Если это El Torito — копируем
    mov [lv_drive - _start], dl         ; его через BIOS целиком в память: так CD работает и на SATA (AHCI),
    mov ax, 0x4B01                      ; где ядро не найдёт привод на старых портах IDE
    mov si, lv_spec - _start
    mov byte [si], 0x13
    int 0x13                            ; "статус эмуляции" (DS:SI -> 19 байт)
    jc .done                            ; настоящая дискета — пусть работает как дискета
    mov al, [lv_spec - _start + 1]
    and al, 0x0F
    jz .done                            ; без эмуляции — не наш случай
    cmp al, 3
    ja .done
    mov ax, 0xE801                      ; памяти хватит? RAM-диск — 56..60 МБ
    int 0x15
    jc .done
    cmp bx, 704                         ; блоков по 64 КБ выше 16 МБ: нужно 44 МБ
    jb .done
    xor ebp, ebp                        ; номер сектора (по дорожке: 18 секторов)
.track:
    mov ax, bp
    xor dx, dx
    mov bx, 36
    div bx                              ; ax = цилиндр, dx = остаток (головка*18)
    mov ch, al
    mov cl, 1
    mov dh, 0
    cmp dx, 18
    jb .h0
    mov dh, 1
.h0:
    mov dl, [lv_drive - _start]
    mov bx, 0x7000
    mov es, bx
    xor bx, bx
    mov di, 3                           ; три попытки
.retry:
    mov ax, 0x0212                      ; прочитать 18 секторов (CHS) -> 0x7000:0
    int 0x13
    jnc .got
    xor ax, ax
    int 0x13                            ; сброс
    dec di
    jnz .retry
    jmp .cd_fail
.got:
    call .unreal
    mov esi, 0x70000
    mov edi, ebp
    shl edi, 9
    add edi, 0x3800000
    mov ecx, 18 * 512 / 4
.copy2:
    mov eax, [fs:esi]
    mov [fs:edi], eax
    add esi, 4
    add edi, 4
    dec ecx
    jnz .copy2
    add ebp, 18
    cmp ebp, 2880
    jb .track
    xor ax, ax
    mov es, ax
    mov dword [es:0x508], 'CDLV'        ; ядру: система с CD уже в памяти
    jmp .done
.cd_fail:
    xor ax, ax
    mov es, ax
.done:
    call vesa_setup                     ; (4.1) настоящий компьютер: экран VESA с разрешением экрана
    popad
    pop es
    pop ds
    retf

.read:                                  ; BIOS: прочитать lv_cnt секторов с lv_lba в 0x70000
    mov si, lv_dap - _start
    mov dl, [lv_drive - _start]
    mov ah, 0x42
    int 0x13
    ret

.unreal:                                ; FS — плоский сегмент на 4 ГБ, остаёмся в реальном режиме
    cli
    lgdt [lv_gdtd - _start]
    mov eax, cr0
    or al, 1
    mov cr0, eax
    jmp short $ + 2
    mov bx, 8
    mov fs, bx
    and al, 0xFE
    mov cr0, eax
    jmp short $ + 2
    xor bx, bx
    mov fs, bx                          ; база 0, но предел (4 ГБ) остаётся
    sti
    ret

lv_drive db 0
lv_spec  times 20 db 0                  ; (4.3) ответ int 13h AX=4B01
lv_dap   db 16, 0
lv_cnt   dw 1
         dw 0, 0x7000                   ; куда: 0x7000:0000
lv_lba   dd 0, 0
lv_gdt   dq 0
         dw 0xFFFF, 0
         db 0, 10010010b, 11001111b, 0  ; данные, 4 ГБ
lv_gdtd  dw 15
         dd lv_gdt                      ; линейный адрес таблицы (ядро лежит с 0x10000)

;------------------------------------------------------------
;  (4.1) Экран VESA (VBE) для настоящих компьютеров. У VirtualBox,
;  QEMU (карта Bochs) и VMware свои видеокарты — там ядро само
;  выбирает размер, а здесь ничего не делаем. Иначе спрашиваем у
;  видеокарты (BIOS, int 0x10, функции 0x4Fxx) режимы с 32 битами на
;  точку и линейной видеопамятью, у монитора (EDID) — его родной
;  размер, выбираем лучший режим и включаем его. Сведения ядру —
;  с адреса 0x520, шрифт 8x16 — на 0x3000 (в режиме VESA шрифта
;  текстового режима уже не прочитать). Shift при загрузке — не
;  включать (старый экран 320x200).
;------------------------------------------------------------
vesa_setup:
    xor ax, ax
    mov es, ax
    mov dword [es:0x520], 0
    test byte [es:0x417], 3             ; нажат Shift?
    jnz .ret
    cmp dword [es:0x504], 65536 - 1024  ; меньше 64 МБ — как раньше, 320x200
    jb .ret
%ifndef VBE_FORCE
    mov dx, 0x1CE                       ; видеокарта Bochs/VirtualBox?
    xor ax, ax
    out dx, ax
    inc dx
    in ax, dx
    and ax, 0xFFF0
    cmp ax, 0xB0C0
    je .ret
    mov ax, 0xB102                      ; VMware SVGA (PCI 15AD:0405)?
    mov cx, 0x0405
    mov dx, 0x15AD
    xor si, si
    int 0x1A
    jc .no_vmw
    test ah, ah
    jz .ret
.no_vmw:
%endif
    mov ax, 0x7000
    mov es, ax
    xor di, di
    mov dword [es:0], 'VBE2'
    mov ax, 0x4F00                      ; сведения о видеокарте
    int 0x10
    cmp ax, 0x004F
    jne .ret
    cmp dword [es:0], 'VESA'
    jne .ret
    mov ax, [es:4]
    mov [vb_ver - _start], ax
    movzx eax, word [es:0x12]           ; видеопамять, блоками по 64 КБ
    shl eax, 16
    mov [vb_vram - _start], eax
    mov ax, [es:0x0E]
    mov [vb_loff - _start], ax
    mov ax, [es:0x10]
    mov [vb_lseg - _start], ax
    mov dword [vb_nat - _start], 0
    mov ax, 0x4F15                      ; EDID монитора — его родной размер
    mov bl, 1
    xor cx, cx
    xor dx, dx
    mov di, 0x200
    int 0x10
    cmp ax, 0x004F
    jne .modes
    cmp dword [es:0x200], 0xFFFFFF00
    jne .modes
    cmp dword [es:0x204], 0x00FFFFFF
    jne .modes
    cmp word [es:0x236], 0              ; первое описание — "лучший режим"
    je .modes
    movzx ax, byte [es:0x23A]
    shr ax, 4
    shl ax, 8
    mov al, [es:0x238]
    mov [vb_nat - _start], ax           ; ширина
    movzx ax, byte [es:0x23D]
    shr ax, 4
    shl ax, 8
    mov al, [es:0x23B]
    mov [vb_nat + 2 - _start], ax       ; высота
.modes:
    mov dword [vb_score - _start], 0
    mov word [vb_mode - _start], 0
    mov word [vb_left - _start], 300
.next:
    dec word [vb_left - _start]
    jz .chosen
    mov fs, [vb_lseg - _start]
    mov si, [vb_loff - _start]
    mov cx, [fs:si]
    add word [vb_loff - _start], 2
    cmp cx, 0xFFFF
    je .chosen
    mov ax, 0x7000
    mov es, ax
    mov di, 0x400
    push cx
    mov ax, 0x4F01                      ; сведения о режиме
    int 0x10
    pop cx
    cmp ax, 0x004F
    jne .next
    mov ax, [es:0x400]
    and ax, 0x91                        ; есть, графика, линейная память
    cmp ax, 0x91
    jne .next
    cmp byte [es:0x419], 32             ; 32 бита на точку
    jne .next
    cmp byte [es:0x41B], 6              ; "прямой цвет"
    jne .next
    cmp dword [es:0x428], 0             ; адрес видеопамяти
    je .next
    movzx eax, word [es:0x412]          ; ширина
    movzx ebx, word [es:0x414]          ; высота
    cmp eax, 640
    jb .next
    cmp ebx, 480
    jb .next
    cmp eax, 1920
    ja .next
    cmp ebx, 1200
    ja .next
    mov dx, [es:0x410]                  ; байт в строке
    cmp word [vb_ver - _start], 0x300
    jb .pitch
    mov dx, [es:0x432]
.pitch:
    mov bp, ax
    shl bp, 2
    cmp dx, bp                          ; строки без "хвостов" (так рисует ядро)
    jne .next
    mov edx, eax
    imul edx, ebx                       ; EDX = точек
    xor bp, bp
    cmp word [vb_nat - _start], 0
    je .fit
    cmp ax, [vb_nat - _start]           ; больше экрана — нельзя
    ja .next
    cmp bx, [vb_nat + 2 - _start]
    ja .next
    jne .fit
    cmp ax, [vb_nat - _start]
    jne .fit
    mov bp, 1                           ; ровно родной размер — лучше всех
.fit:
    push es
    xor si, si
    mov es, si
    cmp dword [es:0x504], 131072 - 1024 ; меньше 128 МБ памяти — до 1024x768
    pop es
    jae .mem_ok
    cmp edx, 1024 * 768
    ja .next
.mem_ok:
    mov esi, edx
    shl esi, 2
    cmp dword [vb_vram - _start], 0
    je .vram_ok
    cmp esi, [vb_vram - _start]
    ja .next
.vram_ok:
    test bp, bp
    jz .score
    or edx, 0x40000000
.score:
    cmp edx, [vb_score - _start]
    jbe .next
    mov [vb_score - _start], edx
    mov [vb_mode - _start], cx
    mov [vb_w - _start], ax
    mov [vb_h - _start], bx
    shl ax, 2
    mov [vb_pitch - _start], ax
    mov eax, [es:0x428]
    mov [vb_lfb - _start], eax
    jmp .next
.chosen:
    cmp word [vb_mode - _start], 0
    je .ret
    mov ax, 0x1130                      ; шрифт 8x16 из BIOS -> 0x3000
    mov bh, 6
    int 0x10
    push ds
    push es
    pop ds
    mov si, bp
    xor ax, ax
    mov es, ax
    mov di, 0x3000
    mov cx, 4096
    cld
    rep movsb
    pop ds
    mov ax, 0x4F02                      ; включить режим (с линейной памятью)
    mov bx, [vb_mode - _start]
    or bx, 0x4000
    int 0x10
    cmp ax, 0x004F
    jne .ret
    xor ax, ax
    mov es, ax
    mov eax, [vb_lfb - _start]
    mov [es:0x524], eax
    mov ax, [vb_w - _start]
    mov [es:0x528], ax
    mov ax, [vb_h - _start]
    mov [es:0x52A], ax
    mov ax, [vb_pitch - _start]
    mov [es:0x52C], ax
    mov ax, [vb_mode - _start]
    mov [es:0x52E], ax
    mov eax, [vb_vram - _start]
    mov [es:0x530], eax
    mov dword [es:0x520], 'VBE!'        ; ядру: экран VESA включён
.ret:
    ret

vb_ver   dw 0
vb_vram  dd 0
vb_loff  dw 0
vb_lseg  dw 0
vb_nat   dw 0, 0
vb_score dd 0
vb_mode  dw 0
vb_left  dw 0
vb_w     dw 0
vb_h     dw 0
vb_pitch dw 0
vb_lfb   dd 0

[bits 32]
stub32:
    cli
    mov esp, 0x90000
    mov edi, __stub_bss_start
    mov ecx, __stub_bss_end
    sub ecx, edi
    xor eax, eax
    cld
    rep stosb
    call stub_unpack                ; вернёт адрес входа ядра (0x100000) или 0 — ошибка
    test eax, eax
    jz .bad
    jmp eax
.bad:
    mov esi, msg_bad
    mov edi, 0xB8000
.c: lodsb
    test al, al
    jz .h
    mov ah, 0x4F
    stosw
    jmp .c
.h: hlt
    jmp .h
msg_bad: db ' Runix: the kernel on this disk is damaged (can not unpack). ', 0
