; ============================================================
;  Runix (ядро на C) — вход в ядро и "заглушки" прерываний.
;
;  _start      — сюда прыгает загрузчик. Ставим стек, чистим
;                переменные (секцию .bss) и вызываем kmain() на C.
;  isrN        — 48 маленьких входов для прерываний:
;                0..31  — исключения процессора (деление на ноль...),
;                32..47 — прерывания устройств (IRQ 0..15:
;                таймер, клавиатура, мышь...).
;  Каждая заглушка кладёт в стек номер прерывания, сохраняет
;  все регистры и вызывает isr_handler() на C (idt.c).
;
;  Сборка: nasm -f elf32 entry.asm -o entry.o
; ============================================================

[bits 32]

extern kmain
extern isr_handler
extern __bss_start
extern __bss_end

section .text.entry
global _start
_start:
    jmp near start32        ; (с 2.7 ядро живёт на 1 МБ; 16-битная часть для флешки — в распаковщике stub/stub.asm)

; ------------------------------------------------------------
;  "Runix на флешке" (Live USB). Загрузчик зовёт это (call far
;  0x1000:0x0008) ещё в реальном режиме, пока работает BIOS.
;  Если загрузились с диска 0x80.. и первый раздел помечен 0x7E
;  ("Runix на флешке"), читаем всю систему (секторы 0..2879,
;  1.44 МБ) через BIOS в память на 56 МБ — RAM-диск, как у Live CD.
;  Адреса выше 1 МБ в реальном режиме не видны — включаем на миг
;  защищённый режим и возвращаемся с сегментом FS "на 4 ГБ"
;  ("unreal mode"), и копируем 32-битными адресами.
;  Ядро узнает об этом по слову 'USBL' по адресу 0x508.
; ------------------------------------------------------------
[bits 32]
start32:
    mov esp, 0x3FF000       ; стек ядра: под 4 МБ (выше — память программ)
    mov edi, __bss_start    ; .bss — переменные без начального
    mov ecx, __bss_end      ; значения; заполняем их нулями
    sub ecx, edi
    xor eax, eax
    cld
    rep stosb
    call kmain
.hang:
    cli
    hlt
    jmp .hang

section .text

; Заглушка без кода ошибки: кладём 0 вместо него, чтобы
; в стеке всегда было одинаково
%macro ISR_NOERR 1
isr%1:
    push dword 0
    push dword %1
    jmp isr_common
%endmacro

; Для некоторых исключений процессор сам кладёт код ошибки
%macro ISR_ERR 1
isr%1:
    push dword %1
    jmp isr_common
%endmacro

%assign i 0
%rep 48
  %if i = 8 || i = 10 || i = 11 || i = 12 || i = 13 || i = 14 || i = 17 || i = 21
    ISR_ERR i
  %else
    ISR_NOERR i
  %endif
  %assign i i + 1
%endrep

; Программные прерывания: 0x80 — системные вызовы программ,
; 0x81 — "уступить процессор" (задача ждёт и отдаёт свой квант)
global isr128, isr129
isr128:
    push dword 0
    push dword 0x80
    jmp isr_common
isr129:
    push dword 0
    push dword 0x81
    jmp isr_common

; Общая часть: сохранить всё, вызвать C, восстановить, вернуться
isr_common:
    pusha                   ; EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI
    push ds
    push es
    push fs
    push gs
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    cld                     ; (4.5) программа могла оставить флаг "назад" (std): копирование в ядре пошло бы не туда
    push esp                ; адрес сохранённых регистров — параметр
    call isr_handler        ; для isr_handler(struct regs *r)
    mov esp, eax            ; isr_handler вернул, чей стек продолжать:
                            ; обычно тот же, а таймер может выбрать
                            ; другую задачу (многозадачность, task.c)
    pop gs
    pop fs
    pop es
    pop ds
    popa
    add esp, 8              ; убираем номер и код ошибки
    iret                    ; возврат из прерывания

; ------------------------------------------------------------
;  Запуск программы в кольце 3 и возврат из неё.
;
;  int enter_user(u32 entry, u32 user_stack, u32 *save)
;    запоминает регистры ядра (где они — в *save; у каждой задачи
;    своё место, программ может быть несколько) и "возвращается из прерывания"
;    (iret) в программу: процессор берёт из стека адрес, сегмент
;    кода программ 0x1B (кольцо 3), флаги, стек программы.
;  void leave_user(int code, u32 saved)
;    вызывается ядром (exit или ошибка программы): возвращает
;    стек ядра, как он был в enter_user, — и enter_user
;    "возвращается" с кодом code.
; ------------------------------------------------------------
global enter_user, leave_user
extern user_enter_hook
enter_user:
    push ebp
    push ebx
    push esi
    push edi
    mov edx, [esp + 28]     ; куда запомнить стек ядра
    mov [edx], esp
    push esp
    call user_enter_hook    ; прерывания из программы — на этот же стек, ниже
    add esp, 4
    mov eax, [esp + 20]     ; адрес входа в программу
    mov ecx, [esp + 24]     ; стек программы
    mov dx, 0x23            ; сегменты данных программы (кольцо 3)
    mov ds, dx
    mov es, dx
    mov fs, dx
    mov gs, dx
    push dword 0x23         ; SS программы
    push ecx                ; ESP программы
    pushfd
    or dword [esp], 0x200   ; прерывания в программе включены
    push dword 0x1B         ; CS программы
    push eax                ; EIP программы
    iretd                   ; "вернуться" в программу, в кольцо 3

leave_user:
    mov eax, [esp + 4]      ; код выхода
    mov esp, [esp + 8]      ; стек ядра — как в enter_user
    mov dx, 0x10
    mov ds, dx
    mov es, dx
    mov fs, dx
    mov gs, dx
    pop edi
    pop esi
    pop ebx
    pop ebp
    sti
    ret                     ; выходим из enter_user с кодом в EAX

; Таблица адресов заглушек — по ней idt.c заполняет IDT
section .data
global isr_table
isr_table:
%assign i 0
%rep 48
    dd isr %+ i
  %assign i i + 1
%endrep
