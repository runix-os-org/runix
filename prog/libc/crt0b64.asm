; rlibc: начало 64-битной большой программы ("RUB6", адреса с 1 ГБ, с 3.1).
; Ядро кладёт строку аргументов на верх памяти и даёт стек под ней.
[bits 64]
extern __libc_start
global _start
section .header
    db 'RUB6'
    dd _start
section .text
_start:
    mov rdi, rsp
    add rdi, 16                 ; строка аргументов — сразу над стеком
    and rsp, ~15
    call __libc_start
    jmp $
