; ============================================================
;  bootx64.asm — загрузчик Runix для компьютеров с UEFI (без BIOS).
;
;  UEFI сам запускает файл \EFI\BOOT\BOOTX64.EFI с FAT-раздела
;  (флешка, CD, диск). Это программа в формате PE (как .exe в
;  Windows) в 64-битном режиме. Наш загрузчик:
;    1. читает с того же раздела RUNIX.IMG — всю систему (дискету
;       1.44 МБ) — в память на 56 МБ: Runix работает оттуда, как
;       с флешки ("Live": ядро узнаёт по слову 'USBL' по адресу 0x508);
;    2. спрашивает у UEFI карту памяти (сколько её) и уходит от UEFI
;       (ExitBootServices);
;    3. кладёт ядро на 0x10000 (из тех же секторов, что boot.asm),
;       шрифт 8x8 на 0x2000 (BIOS-а нет — шрифт свой), сведения на 0x500;
;    4. выключает экран UEFI (BGA), переходит из 64-битного режима
;       в 32-битный защищённый без страниц — как после boot.asm —
;       и прыгает в ядро.
;
;  Собирается: nasm -f bin efi/bootx64.asm -o build/BOOTX64.EFI
;  Заголовок PE — вручную: секция кода и пустая секция .reloc
;  (код не зависит от адреса — всё через RIP).
; ============================================================
[bits 64]
default rel

IMAGE_BASE equ 0x10000000
LIVE_ADDR  equ 0x3800000            ; RAM-диск (как entry.asm usb_live)
IMG_SIZE   equ 2880 * 512
IMG_PAGES  equ IMG_SIZE / 4096

; ---------- заголовок MZ / PE ----------
mz:
    dw 'MZ'
    times 0x3C - ($ - mz) db 0
    dd pe - mz
pe:
    dd 'PE'                         ; "PE\0\0"
    dw 0x8664                       ; x86-64
    dw 2                            ; секций: .text, .reloc
    dd 0, 0, 0
    dw opt_end - opt                ; размер "необязательного" заголовка
    dw 0x0206                       ; исполняемый, без отладки
opt:
    dw 0x20B                        ; PE32+
    db 0, 0
    dd text_end - text              ; размер кода
    dd 0, 0
    dd entry - mz                   ; точка входа (RVA)
    dd text - mz                    ; начало кода
    dq IMAGE_BASE
    dd 0x1000, 0x1000               ; выравнивание в памяти и в файле
    dw 0, 0, 0, 0, 0, 0
    dd 0
    dd image_end - mz               ; размер образа в памяти
    dd text - mz                    ; размер заголовков
    dd 0                            ; контрольная сумма
    dw 10                           ; подсистема: приложение EFI
    dw 0
    dq 0x10000, 0x1000, 0x10000, 0x1000
    dd 0
    dd 16                           ; каталогов данных
    times 5 dq 0                    ; экспорт, импорт, ресурсы, исключения, сертификаты
    dd reloc - mz, reloc_end - reloc   ; 5: перемещения
    times 10 dq 0
opt_end:
    ; секции
    db '.text', 0, 0, 0
    dd text_end - text, text - mz, text_end - text, text - mz
    dd 0, 0
    dw 0, 0
    dd 0xE0000020                   ; код, читать, писать, выполнять
    db '.reloc', 0, 0
    dd reloc_end - reloc, reloc - mz, 0x1000, reloc - mz
    dd 0, 0
    dw 0, 0
    dd 0x42000040
    times 0x1000 - ($ - mz) db 0

; ============================================================
text:
; UEFI зовёт нас как функцию Microsoft x64: RCX — ImageHandle, RDX — SystemTable
entry:
    sub rsp, 0x68                   ; место под аргументы (кратно 16 с адресом возврата)
    mov [image_handle], rcx
    mov [systab], rdx
    mov rax, [rdx + 96]             ; BootServices
    mov [bs], rax
    mov rax, [rdx + 64]             ; ConOut
    mov [conout], rax

    lea rdx, [msg_hello]
    call print

    ; --- наш раздел: LoadedImage -> DeviceHandle -> SimpleFileSystem -> корень ---
    mov rcx, [image_handle]
    lea rdx, [guid_loaded_image]
    lea r8, [loaded_image]
    mov rax, [bs]
    call [rax + 152]                ; HandleProtocol
    test rax, rax
    jnz fail
    mov rax, [loaded_image]
    mov rcx, [rax + 24]             ; DeviceHandle
    lea rdx, [guid_sfs]
    lea r8, [sfs]
    mov rax, [bs]
    call [rax + 152]
    test rax, rax
    jnz fail
    mov rcx, [sfs]
    lea rdx, [root]
    call [rcx + 8]                  ; OpenVolume
    test rax, rax
    jnz fail

    ; --- RUNIX.IMG ---
    mov rcx, [root]
    lea rdx, [file]
    lea r8, [name_img]
    mov r9, 1                       ; только читать
    mov qword [rsp + 32], 0
    call [rcx + 8]                  ; Open
    mov [no_file], rax              ; не 0 — файла нет: Runix установлен на жёсткий диск

    ; память под систему: ровно на 56 МБ (там её ждёт ядро); не дали — где-нибудь, потом скопируем
    mov qword [img_buf], LIVE_ADDR
    mov ecx, 2                      ; AllocateAddress
    mov edx, 2                      ; EfiLoaderData
    mov r8, IMG_PAGES
    lea r9, [img_buf]
    mov rax, [bs]
    call [rax + 40]                 ; AllocatePages
    test rax, rax
    jz .have_mem
    xor ecx, ecx                    ; AllocateAnyPages
    mov edx, 2
    mov r8, IMG_PAGES
    lea r9, [img_buf]
    mov rax, [bs]
    call [rax + 40]
    test rax, rax
    jnz fail
.have_mem:
    cmp qword [no_file], 0
    jne disk_mode
    mov qword [img_len], IMG_SIZE
    mov rcx, [file]
    lea rdx, [img_len]
    mov r8, [img_buf]
    call [rcx + 32]                 ; Read
    test rax, rax
    jnz fail
    cmp qword [img_len], 400 * 512
    jb fail

    lea rdx, [msg_loaded]
    call print
have_system:
    ; --- (4.1) экран UEFI (GOP) для настоящих компьютеров: у них может не быть текстового режима VGA ---
    ; У VirtualBox/QEMU (Bochs) и VMware свои видеокарты — там как раньше.
    mov dword [gop_on], 0
%ifndef VBE_FORCE
    mov dx, 0x1CE
    xor ax, ax
    out dx, ax
    mov dx, 0x1CF
    in ax, dx
    and ax, 0xFFF0
    cmp ax, 0xB0C0
    je .gop_done
    xor ebx, ebx
.gop_vm:
    mov eax, ebx
    shl eax, 11
    or eax, 0x80000000
    mov dx, 0xCF8
    out dx, eax
    mov dx, 0xCFC
    in eax, dx
    cmp eax, 0x040515AD             ; VMware SVGA II
    je .gop_done
    inc ebx
    cmp ebx, 32
    jb .gop_vm
%endif
    lea rcx, [guid_gop]
    xor edx, edx
    lea r8, [gop]
    mov rax, [bs]
    call [rax + 320]                ; LocateProtocol(GOP)
    test rax, rax
    jnz .gop_done
    mov rax, [gop]
    mov rax, [rax + 24]             ; Mode
    mov rcx, [rax + 24]             ; FrameBufferBase
    add rcx, [rax + 32]             ; + размер
    mov rdx, 0x100000000
    cmp rcx, rdx                    ; видеопамять выше 4 ГБ — ядру не видна
    ja .gop_done
    mov qword [gop_area], 0
    mov dword [gop_best], -1
    xor r12d, r12d
.gop_q:
    mov rax, [gop]
    mov rax, [rax + 24]
    cmp r12d, [rax]                 ; MaxMode
    jae .gop_pick
    mov rcx, [gop]
    mov edx, r12d
    lea r8, [gop_isz]
    lea r9, [gop_info]
    call [rcx]                      ; QueryMode
    test rax, rax
    jnz .gop_n
    mov rsi, [gop_info]
    cmp dword [rsi + 12], 1         ; синий, зелёный, красный, пусто — как у нас
    jne .gop_n
    mov eax, [rsi + 4]
    mov edx, [rsi + 8]
    cmp eax, [rsi + 32]             ; строки без "хвостов"
    jne .gop_n
    cmp eax, 640
    jb .gop_n
    cmp edx, 480
    jb .gop_n
    cmp eax, 1920
    ja .gop_n
    cmp edx, 1200
    ja .gop_n
    imul eax, edx
    cmp rax, [gop_area]
    jbe .gop_n
    mov [gop_area], rax
    mov [gop_best], r12d
.gop_n:
    inc r12d
    jmp .gop_q
.gop_pick:
    cmp dword [gop_best], -1
    je .gop_done
    mov rax, [gop]
    mov rax, [rax + 24]
    mov edx, [gop_best]
    cmp edx, [rax + 4]              ; уже включён?
    je .gop_set
    mov rcx, [gop]
    call [rcx + 8]                  ; SetMode
    test rax, rax
    jnz .gop_done
.gop_set:
    mov rax, [gop]
    mov rax, [rax + 24]
    mov rsi, [rax + 8]              ; Info
    cmp dword [rsi + 12], 1
    jne .gop_done
    mov ecx, [rsi + 4]
    cmp ecx, [rsi + 32]
    jne .gop_done
    mov [gop_w], ecx
    mov ecx, [rsi + 8]
    mov [gop_h], ecx
    mov rcx, [rax + 24]
    mov [gop_fb], rcx
    mov rcx, [rax + 32]
    mov [gop_fbsz], rcx
    mov dword [gop_on], 1
.gop_done:

    ; --- карта памяти и уход от UEFI (между ними — ничего: карта должна быть свежей) ---
.map:
    mov qword [map_size], MAP_MAX
    lea rcx, [map_size]
    lea rdx, [map]
    lea r8, [map_key]
    lea r9, [desc_size]
    lea rax, [desc_ver]
    mov [rsp + 32], rax
    mov rax, [bs]
    call [rax + 56]                 ; GetMemoryMap
    test rax, rax
    jnz fail
    ; сколько памяти: самый высокий конец обычной памяти ниже 4 ГБ
    ; (с 3.1) и самый большой кусок обычной памяти выше 4 ГБ -> hi_start / hi_size
    mov qword [hi_start], 0
    mov qword [hi_size], 0
    mov qword [hi_total], 0
    xor r10, r10                    ; верх
    lea rsi, [map]
    mov rcx, [map_size]
    add rcx, rsi
.scan:
    cmp rsi, rcx
    jae .scanned
    mov eax, [rsi]                  ; тип
    cmp eax, 7                      ; EfiConventionalMemory
    je .usable
    cmp eax, 1                      ; LoaderCode .. BootServicesData (1..4) — после ухода тоже наши
    jb .skip
    cmp eax, 4
    ja .skip
.usable:
    mov rax, [rsi + 8]              ; PhysicalStart
    mov rdx, [rsi + 24]             ; NumberOfPages
    shl rdx, 12
    add rdx, rax
    mov r11, 0x100000000
    cmp rax, r11
    jb .low
    cmp dword [rsi], 7              ; выше 4 ГБ — только свободная память
    jne .skip
    mov r8, rdx
    sub r8, rax                     ; размер куска
    add [hi_total], r8              ; (4.3) и вся память выше 4 ГБ — для сервера до 512 ГБ и больше
    cmp r8, [hi_size]
    jbe .skip
    mov [hi_size], r8
    mov [hi_start], rax
    jmp .skip
.low:
    cmp rdx, r11
    jbe .top
    mov rdx, r11
.top:
    cmp rdx, r10
    jbe .skip
    mov r10, rdx
.skip:
    add rsi, [desc_size]
    jmp .scan
.scanned:
    mov [mem_top], r10
    mov rcx, [image_handle]
    mov rdx, [map_key]
    mov rax, [bs]
    call [rax + 232]                ; ExitBootServices
    test rax, rax
    jnz .map                        ; карта успела измениться — ещё раз

    ; ===== дальше UEFI нет: всё сами =====
    cli
    cld
    ; система — на 56 МБ (если UEFI дал память в другом месте)
    mov rsi, [img_buf]
    mov rdi, LIVE_ADDR
    cmp rsi, rdi
    je .in_place
    mov rcx, IMG_SIZE / 8
    cld
    rep movsq
.in_place:
    ; ядро: сектор i -> 0x10000 + i*512, сектора дискеты — как в boot.asm
    xor ebx, ebx                    ; i
.kcopy:
    mov eax, ebx
    cmp ebx, 300
    jb .p1
    cmp ebx, 436
    jb .p2
    cmp ebx, 535
    jb .p3
    lea eax, [rbx - 535 + 101]      ; 101..263
    jmp .lba
.p1: lea eax, [rbx + 400]           ; 400..699
    jmp .lba
.p2: lea eax, [rbx - 300 + 264]     ; 264..399
    jmp .lba
.p3: lea eax, [rbx - 436 + 1]       ; 1..99
.lba:
    mov esi, eax
    shl rsi, 9
    add rsi, LIVE_ADDR
    mov edi, ebx
    shl rdi, 9
    add rdi, 0x10000
    mov ecx, 512 / 8
    rep movsq
    inc ebx
    cmp ebx, 698
    jb .kcopy
    ; шрифт 8x8 -> 0x2000
    lea rsi, [font8]
    mov edi, 0x2000
    mov ecx, 1024 / 8
    rep movsq
    ; сведения для ядра
    mov byte [abs 0x500], 0x80      ; "загрузились с диска"
    mov rax, [mem_top]
    sub rax, 0x100000
    shr rax, 10
    mov [abs 0x504], eax            ; КБ памяти выше 1 МБ
    mov dword [abs 0x508], 'USBL'   ; система уже в памяти
    cmp qword [no_file], 0
    je .live
    mov dword [abs 0x508], 0        ; установлен на диск: ядро работает с диском само
.live:
    ; (с 3.1) где таблицы ACPI: в UEFI их адрес — в таблице конфигурации, а не в памяти BIOS
    mov rbx, [systab]
    mov rcx, [rbx + 104]            ; NumberOfTableEntries
    mov rsi, [rbx + 112]            ; ConfigurationTable: по 24 байта (GUID, адрес)
    xor edi, edi
.acpi_loop:
    test rcx, rcx
    jz .acpi_done
    mov rax, [rsi]
    mov rdx, 0x11d3e4f18868e871     ; ACPI 2.0
    cmp rax, rdx
    je .acpi_v2
    mov rdx, 0x11d32d88eb9d2d30     ; ACPI 1.0 — если 2.0 не найдём
    cmp rax, rdx
    jne .acpi_next
    mov rdi, [rsi + 16]
    jmp .acpi_next
.acpi_v2:
    mov rdi, [rsi + 16]
    jmp .acpi_done
.acpi_next:
    add rsi, 24
    dec rcx
    jmp .acpi_loop
.acpi_done:
    mov [abs 0x50C], edi            ; ядро: power.c (0 — искать как в BIOS)
    mov dword [abs 0x520], 0        ; (4.1) экран VESA/GOP: сведения ядру, как у stub.asm (BIOS)
    cmp dword [gop_on], 1
    jne .no_gop
    mov eax, [gop_fb]
    mov [abs 0x524], eax
    mov eax, [gop_w]
    mov [abs 0x528], ax
    mov eax, [gop_h]
    mov [abs 0x52A], ax
    mov eax, [gop_w]
    shl eax, 2
    mov [abs 0x52C], ax
    mov word [abs 0x52E], 0xEF1     ; "режим" — от UEFI
    mov eax, [gop_fbsz]
    mov [abs 0x530], eax
    lea rsi, [font16]               ; шрифт 8x16 -> 0x3000
    mov edi, 0x3000
    mov ecx, 4096 / 8
    rep movsq
    mov dword [abs 0x520], 'VBE!'
.no_gop:
    ; (с 3.1) память выше 4 ГБ: начало (с запасом до 2 МБ) и размер — в МБ
    mov rax, [hi_start]
    add rax, 0x1FFFFF
    and rax, ~0x1FFFFF
    mov rdx, [hi_start]
    add rdx, [hi_size]
    sub rdx, rax
    jbe .no_hi
    shr rax, 20
    shr rdx, 20
    mov [abs 0x510], eax
    mov [abs 0x514], edx
    jmp .hi_done
.no_hi:
    mov dword [abs 0x510], 0
    mov dword [abs 0x514], 0
.hi_done:
    mov rax, [hi_total]             ; (4.3) вся память выше 4 ГБ, МБ -> 0x518
    shr rax, 20
    mov [abs 0x518], eax
    cmp dword [gop_on], 1           ; (4.1) экран UEFI оставляем: текстового режима VGA может и не быть
    je to32
    ; экран UEFI (BGA) выключить — ядро само включит, что ему нужно
    mov dx, 0x1CE
    mov ax, 4
    out dx, ax
    mov dx, 0x1CF
    xor ax, ax
    out dx, ax
    ; видеокарта VMware SVGA II (VMware, VMSVGA): выключить её режим — иначе текст не виден
    xor ebx, ebx                    ; устройство 0..31 на шине 0
.pci:
    mov eax, ebx
    shl eax, 11
    or eax, 0x80000000
    mov dx, 0xCF8
    out dx, eax
    mov dx, 0xCFC
    in eax, dx
    cmp eax, 0x040515AD             ; VMware SVGA II
    jne .pci_next
    mov eax, ebx
    shl eax, 11
    or eax, 0x80000010              ; BAR0 — порты
    mov dx, 0xCF8
    out dx, eax
    mov dx, 0xCFC
    in eax, dx
    and eax, ~3
    mov edx, eax                    ; индекс
    mov ecx, eax
    mov eax, 1                      ; SVGA_REG_ENABLE
    out dx, eax
    lea edx, [rcx + 1]              ; значение
    xor eax, eax
    out dx, eax
.pci_next:
    inc ebx
    cmp ebx, 32
    jb .pci
    ; текстовый экран 80x25, как оставил бы BIOS: регистры VGA, шрифт 8x16 в слой 2, палитра
    lea rsi, [mode_text]
    call vga_regs
    mov dx, 0x3C4                   ; слой 2 — по адресу 0xA0000
    mov ax, 0x0402
    out dx, ax
    mov ax, 0x0604
    out dx, ax
    mov dx, 0x3CE
    mov ax, 0x0204
    out dx, ax
    mov ax, 0x0005
    out dx, ax
    mov ax, 0x0406
    out dx, ax
    lea rsi, [font16]
    mov edi, 0xA0000
    xor ecx, ecx
.font:
    movsq                           ; 16 байт буквы, потом 16 пустых
    movsq
    xor eax, eax
    stosq
    stosq
    inc ecx
    cmp ecx, 256
    jb .font
    lea rsi, [mode_text]
    call vga_regs                   ; снова обычный текстовый доступ
    mov dx, 0x3C8                   ; ЦАП: 64 цвета EGA (BIOS делает так же)
    xor al, al
    out dx, al
    mov dx, 0x3C9
    xor ecx, ecx
.dac:
    mov eax, ecx                    ; красный: бит 2 — 0x2A, бит 5 — 0x15
    shr eax, 2
    and eax, 1
    imul eax, 0x2A
    mov ebx, ecx
    shr ebx, 5
    and ebx, 1
    imul ebx, 0x15
    add eax, ebx
    out dx, al
    mov eax, ecx                    ; зелёный: биты 1 и 4
    shr eax, 1
    and eax, 1
    imul eax, 0x2A
    mov ebx, ecx
    shr ebx, 4
    and ebx, 1
    imul ebx, 0x15
    add eax, ebx
    out dx, al
    mov eax, ecx                    ; синий: биты 0 и 3
    and eax, 1
    imul eax, 0x2A
    mov ebx, ecx
    shr ebx, 3
    and ebx, 1
    imul ebx, 0x15
    add eax, ebx
    out dx, al
    inc ecx
    cmp ecx, 64
    jb .dac
    mov edi, 0xB8000                ; пустой экран: серые пробелы
    mov eax, 0x07200720
    mov ecx, 80 * 25 / 2
    rep stosd

    ; --- из 64-битного режима в 32-битный: свой GDT, сегмент 32-битного кода ---
to32:
    lea rax, [gdt]
    mov [gdt_base], rax
    lgdt [gdt_desc]
    lea rax, [prot32]
    push 0x08
    push rax
    retfq                           ; дальний возврат: CS = 0x08 (32-битный код)

[bits 32]
prot32:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov fs, ax
    mov gs, ax
    mov eax, cr0                    ; выключить страницы — значит, и 64-битный режим
    and eax, 0x7FFFFFFF
    mov cr0, eax
    mov ecx, 0xC0000080             ; EFER: снять LME
    rdmsr
    and eax, ~0x100
    wrmsr
    mov eax, cr4                    ; PAE и прочее — ядро включит своё
    and eax, ~0x20
    mov cr4, eax
    xor eax, eax
    mov cr3, eax
    mov esp, 0x90000
    jmp 0x08:0x10000                ; в ядро!

[bits 64]
; --- регистры VGA из таблицы (как vga.c write_regs): RSI — таблица ---
vga_regs:
    mov dx, 0x3C2
    lodsb
    out dx, al
    xor ecx, ecx
.seq:
    mov dx, 0x3C4
    mov al, cl
    out dx, al
    inc dx
    lodsb
    out dx, al
    inc ecx
    cmp ecx, 5
    jb .seq
    mov dx, 0x3D4                   ; снять защиту CRTC 0..7
    mov al, 0x11
    out dx, al
    inc dx
    in al, dx
    and al, 0x7F
    out dx, al
    xor ecx, ecx
.crtc:
    mov dx, 0x3D4
    mov al, cl
    out dx, al
    inc dx
    lodsb
    cmp ecx, 0x11
    jne .c1
    and al, 0x7F
.c1:
    out dx, al
    inc ecx
    cmp ecx, 25
    jb .crtc
    xor ecx, ecx
.gc:
    mov dx, 0x3CE
    mov al, cl
    out dx, al
    inc dx
    lodsb
    out dx, al
    inc ecx
    cmp ecx, 9
    jb .gc
    xor ecx, ecx
.attr:
    mov dx, 0x3DA
    in al, dx
    mov dx, 0x3C0
    mov al, cl
    out dx, al
    lodsb
    out dx, al
    inc ecx
    cmp ecx, 21
    jb .attr
    mov dx, 0x3DA
    in al, dx
    mov dx, 0x3C0
    mov al, 0x20
    out dx, al
    ret

; --- Runix на жёстком диске: найти диск (не раздел) с разделом типа 7F и прочитать
;     его секторы 0..2879 (там ядро — как на дискете, см. make_disk.sh / install) ---
disk_mode:
    mov ecx, 2                      ; ByProtocol
    lea rdx, [guid_blockio]
    xor r8, r8
    lea r9, [nhandles]
    lea rax, [handles]
    mov [rsp + 32], rax
    mov rax, [bs]
    call [rax + 312]                ; LocateHandleBuffer
    test rax, rax
    jnz no_image
    xor ebx, ebx
.next_h:
    cmp rbx, [nhandles]
    jae no_image
    mov rax, [handles]
    mov rcx, [rax + rbx * 8]
    lea rdx, [guid_blockio]
    lea r8, [bio]
    mov rax, [bs]
    call [rax + 152]                ; HandleProtocol
    inc rbx
    test rax, rax
    jnz .next_h
    mov rcx, [bio]
    mov rax, [rcx + 8]              ; Media
    cmp byte [rax + 5], 0           ; MediaPresent
    je .next_h
    cmp byte [rax + 6], 0           ; LogicalPartition — нам нужен весь диск
    jne .next_h
    cmp dword [rax + 12], 512       ; BlockSize
    jne .next_h
    mov edx, [rax]                  ; MediaId
    xor r8, r8                      ; LBA 0
    mov r9, 512
    mov rax, [img_buf]
    mov [rsp + 32], rax
    call [rcx + 24]                 ; ReadBlocks
    test rax, rax
    jnz .next_h
    mov rsi, [img_buf]
    cmp word [rsi + 510], 0xAA55
    jne .next_h
    mov ecx, 4
    lea rdi, [rsi + 446 + 4]
.ptype:
    cmp byte [rdi], 0x7F
    je .found
    add rdi, 16
    loop .ptype
    jmp .next_h
.found:
    mov rcx, [bio]
    mov rax, [rcx + 8]
    mov edx, [rax]
    xor r8, r8
    mov r9, IMG_SIZE
    mov rax, [img_buf]
    mov [rsp + 32], rax
    call [rcx + 24]                 ; секторы 0..2879 разом
    test rax, rax
    jnz .next_h
    lea rdx, [msg_disk]
    call print
    jmp have_system

; --- вывод строки (UTF-16) через ConOut ---
print:
    sub rsp, 0x28
    mov rcx, [conout]
    call [rcx + 8]                  ; OutputString(This, String)
    add rsp, 0x28
    ret
no_image:
    lea rdx, [msg_noimg]
    call print
    jmp halt
fail:
    lea rdx, [msg_fail]
    call print
halt:
    hlt
    jmp halt

; ---------- данные ----------
align 8
image_handle dq 0
systab       dq 0
bs           dq 0
conout       dq 0
loaded_image dq 0
sfs          dq 0
root         dq 0
file         dq 0
img_buf      dq 0
img_len      dq 0
map_size     dq 0
map_key      dq 0
desc_size    dq 0
desc_ver     dq 0
mem_top      dq 0
hi_start     dq 0
hi_size      dq 0
hi_total     dq 0
no_file      dq 0
nhandles     dq 0
handles      dq 0
bio          dq 0
gop          dq 0
gop_info     dq 0
gop_isz      dq 0
gop_area     dq 0
gop_fb       dq 0
gop_fbsz     dq 0
gop_best     dd 0
gop_on       dd 0
gop_w        dd 0
gop_h        dd 0

guid_loaded_image: dd 0x5B1B31A1
                   dw 0x9562, 0x11D2
                   db 0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
guid_blockio:      dd 0x964E5B21
                   dw 0x6459, 0x11D2
                   db 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
guid_gop:          dd 0x9042A9DE
                   dw 0x23DC, 0x4A38
                   db 0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0x80, 0x51, 0x6A
guid_sfs:          dd 0x964E5B22
                   dw 0x6459, 0x11D2
                   db 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B

name_img:   dw __utf16__('\RUNIX.IMG'), 0
msg_hello:  dw __utf16__(`Runix UEFI loader\r\n`), 0
msg_loaded: dw __utf16__(`RUNIX.IMG loaded, starting Runix...\r\n`), 0
msg_noimg:  dw __utf16__(`Runix not found: no RUNIX.IMG and no Runix partition on the disks.\r\n`), 0
msg_disk:   dw __utf16__(`Runix found on the hard disk, starting...\r\n`), 0
msg_fail:   dw __utf16__(`Runix: UEFI error, can not start.\r\n`), 0

align 8
gdt:
    dq 0
    dq 0x00CF9A000000FFFF           ; 0x08: код 32 бита, 0..4 ГБ
    dq 0x00CF92000000FFFF           ; 0x10: данные
gdt_desc:
    dw 23
gdt_base:
    dq 0

font8: incbin "efi/font8.bin"
font16: incbin "efi/font16.bin"             ; текстовый шрифт 8x16 (у компьютеров с BIOS он в видеокарте сам)
mode_text:                                  ; 80x25, как vga.c
    db 0x67
    db 0x03, 0x00, 0x03, 0x00, 0x02
    db 0x5F, 0x4F, 0x50, 0x82, 0x55, 0x81, 0xBF, 0x1F, 0x00, 0x4F, 0x0D, 0x0E, 0x00, 0x00, 0x00, 0x50
    db 0x9C, 0x0E, 0x8F, 0x28, 0x1F, 0x96, 0xB9, 0xA3, 0xFF
    db 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x0E, 0x00, 0xFF
    db 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x14, 0x07, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F
    db 0x0C, 0x00, 0x0F, 0x08, 0x00

align 16
MAP_MAX equ 0x8000
map: times MAP_MAX db 0

    times (($ - mz + 0xFFF) & ~0xFFF) - ($ - mz) db 0
text_end:
; пустая таблица перемещений: один блок без записей (код от адреса не зависит)
reloc:
    dd 0, 10
    dw 0
reloc_end:
    times 0x1000 - ($ - reloc) db 0
image_end:
