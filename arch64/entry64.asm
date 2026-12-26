;============================================================
;  arch64/entry64.asm — вход 64-битного ядра Runix (x86-64).
;
;  Загрузчики (boot.asm, efi/bootx64.asm) те же, что у 32-битного:
;  кладут ядро на 0x10000 и прыгают туда в 32-битном защищённом
;  режиме без страниц. Здесь мы:
;    1. чистим .bss (там и таблицы страниц);
;    2. строим таблицы: первые 4 ГБ "как есть" (страницы по 2 МБ,
;       первые 2 МБ — по 4 КБ, страницы 0 нет: ловим NULL);
;    3. включаем PAE, длинный режим (EFER.LME), страницы, SSE;
;    4. прыгаем в 64-битный код и зовём kmain().
;  Ниже — входы прерываний (isrN): сохраняют все 15 регистров в
;  struct regs (runix.h) и зовут isr_handler(), как у 32 бит.
;
;  Сборка: nasm -f elf64 arch64/entry64.asm
;============================================================
[bits 32]
extern kmain
extern isr_handler
extern __bss_start
extern __bss_end
extern pml4, pdpt, pd0, pt0
extern __text_start, __ro_end

section .text.entry
global _start
_start:
    jmp near start32

[bits 32]
start32:
    cli
    mov esp, 0x3FF000
    ; есть ли у процессора 64-битный режим? (CPUID 0x80000001, EDX бит 29)
    mov eax, 0x80000000
    cpuid
    cmp eax, 0x80000001
    jb no64
    mov eax, 0x80000001
    cpuid
    test edx, 1 << 29
    jz no64
    mov edi, __bss_start            ; .bss — нули (до таблиц страниц: они там же)
    mov ecx, __bss_end
    sub ecx, edi
    xor eax, eax
    cld
    rep stosb
    ; PML4[0] -> PDPT, PDPT[0..3] -> 4 каталога по 1 ГБ (страницы 2 МБ)
    mov eax, pdpt
    or eax, 7
    mov [pml4], eax
    mov edi, pdpt
    mov eax, pd0
    or eax, 7
    mov ecx, 4
.pdpt:
    mov [edi], eax
    add edi, 8
    add eax, 4096
    loop .pdpt
    ; 4 каталога подряд (pd0 .. pd0 + 4*4096): 2048 записей по 2 МБ
    mov edi, pd0
    xor eax, eax
    mov ecx, 2048
    xor edx, edx                    ; старшие 32 бита адреса
.pd:
    mov ebx, eax
    or ebx, 0x83                    ; есть, запись, большая (регистры устройств — без кэша: paging_map_4mb_nc)
    mov [edi], ebx
    mov [edi + 4], edx
    add edi, 8
    add eax, 0x200000
    loop .pd
    ; первые 2 МБ — мелкими страницами: страницы 0 нет, код ядра — только чтение
    mov edi, pt0
    xor eax, eax
    mov ecx, 512
.pt:
    mov ebx, eax
    or ebx, 3
    cmp eax, __text_start
    jb .rw
    cmp eax, __ro_end
    jae .rw
    and ebx, ~2
.rw:
    mov [edi], ebx
    mov dword [edi + 4], 0
    add edi, 8
    add eax, 4096
    loop .pt
                                    ; (страницу 0 уберёт paging_init: kmain сперва читает сведения на 0x500)
    mov eax, pt0
    or eax, 3
    mov [pd0], eax
    mov dword [pd0 + 4], 0
    ; PAE + SSE (OSFXSR, OSXMMEXCPT)
    mov eax, cr4
    or eax, 0x20 | 0x200 | 0x400
    mov cr4, eax
    mov eax, pml4
    mov cr3, eax
    mov ecx, 0xC0000080             ; EFER: длинный режим
    rdmsr
    or eax, 0x100
    wrmsr
    mov eax, cr0
    and eax, ~0x4                   ; EM = 0 (сопроцессор есть)
    or eax, 0x80010002              ; PG, WP, MP
    mov cr0, eax
    lgdt [gdt64_desc]
    jmp 0x08:long_entry

; старый процессор: написать на экране и остановиться
no64:
    mov esi, msg_no64
    mov edi, 0xB8000 + 160 * 2
.c: lodsb
    test al, al
    jz .h
    mov ah, 0x4F
    stosw
    jmp .c
.h: hlt
    jmp .h
msg_no64: db ' This is the 64-bit Runix: this processor is 32-bit. Please use the 32-bit Runix image. ', 0

align 8
gdt64:
    dq 0
    dq 0x00AF9B000000FFFF           ; 0x08: код 64 бита (бит "использовался" — заранее: страница кода только для чтения)
    dq 0x00CF93000000FFFF           ; 0x10: данные
gdt64_desc:
    dw 23
    dd gdt64

[bits 64]
long_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    xor ax, ax
    mov fs, ax
    mov gs, ax
    mov rsp, 0x3FF000
    fninit
    call kmain
.hang:
    cli
    hlt
    jmp .hang

section .text

%macro ISR_NOERR 1
isr%1:
    push qword 0
    push qword %1
    jmp isr_common
%endmacro
%macro ISR_ERR 1
isr%1:
    push qword %1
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

global isr128, isr129
isr128:
    push qword 0
    push qword 0x80
    jmp isr_common
isr129:
    push qword 0
    push qword 0x81
    jmp isr_common

align 4
isr_mxcsr: dd 0x1F80                ; дробные числа ядра: без ошибок-исключений
; порядок — как struct regs (runix.h, ветка __x86_64__): r15 первым (ниже всех)
isr_common:
    push rax
    push rcx
    push rdx
    push rbx
    push rbp
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    cld
    ; (4.5) дробные регистры (x87 и SSE) прерванной программы — сразу под struct regs: ядро само считает в SSE,
    ; и раньше любое прерывание портило программе числа. При смене задачи task.c (fpu_out) берёт их отсюда
    mov rdi, rsp
    mov rbx, rsp
    sub rsp, 512
    and rsp, -16
    fxsave [rsp]
    fninit
    ldmxcsr [rel isr_mxcsr]
    call isr_handler                ; вернёт, чей стек продолжать (адрес ниже 4 ГБ)
    cmp eax, ebx
    jne .other                      ; другая задача: её регистры уже поставил fpu_in
    fxrstor [rsp]
.other:
    mov esp, eax                    ; (старшие 32 бита RSP обнуляются — адреса у нас ниже 4 ГБ)
    test byte [rsp + 18 * 8], 3     ; (4.5) возвращаемся в программу (CS: кольцо 3)? iretq не восстанавливает DS/ES:
    jz .kern                        ; другая программа закончилась (leave_user: DS = 0x10) — и эта получила бы
    mov eax, 0x23                   ; пустой DS (General protection fault; так падала служба SSH)
    mov ds, ax
    mov es, ax
.kern:
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    pop rdx
    pop rcx
    pop rax
    add rsp, 16                     ; номер и код ошибки
    iretq

; ------------------------------------------------------------
;  int enter_user(u32 entry, u32 stack, u32 *save) — в программу (кольцо 3,
;  32-битный режим совместимости: программы Runix — 32-битные).
;  void leave_user(int code, u32 saved) — обратно в ядро.
; ------------------------------------------------------------
global enter_user, enter_user64, leave_user
extern user_enter_hook
; (с 3.0) то же для 64-битной программы (файл "RUN6"): CS = 0x4B
enter_user64:
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15
    mov [rdx], esp
    mov r12d, edi
    mov r13d, esi
    mov edi, esp
    call user_enter_hook
    mov ax, 0x23
    mov ds, ax
    mov es, ax
    push qword 0x23                 ; SS
    push r13                        ; RSP
    pushfq
    or qword [rsp], 0x200
    push qword 0x4B                 ; CS: 64-битный код программ
    push r12                        ; RIP
    iretq

enter_user:
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15
    mov [rdx], esp                  ; *save = стек ядра (ниже 4 ГБ)
    mov r12d, edi                   ; вход
    mov r13d, esi                   ; стек программы
    mov edi, esp
    call user_enter_hook            ; прерывания из программы — на этот стек, ниже
    mov ax, 0x23
    mov ds, ax
    mov es, ax
    push qword 0x23                 ; SS
    push r13                        ; RSP
    pushfq
    or qword [rsp], 0x200
    push qword 0x1B                 ; CS: 32-битный код программ
    push r12                        ; RIP
    iretq

leave_user:
    mov eax, edi                    ; код выхода
    mov esp, esi                    ; стек ядра — как в enter_user
    mov dx, 0x10
    mov ds, dx
    mov es, dx
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    sti
    ret

section .data
global isr_table
isr_table:
%assign i 0
%rep 48
    dd isr %+ i
  %assign i i + 1
%endrep
