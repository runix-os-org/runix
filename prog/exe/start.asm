; начало загрузчика .exe (адрес 0x780000): обнулить переменные и вызвать exe_main
[bits 32]
global _start, exe_call
extern exe_main, __bss_start, __bss_end
section .start progbits alloc exec
_start:
    cld
    mov edi, __bss_start
    mov ecx, __bss_end
    sub ecx, edi
    xor eax, eax
    rep stosb
    push dword 0x7FFF00
    call exe_main
    jmp $
section .text
; int exe_call(адрес, a, b, c): вызвать функцию Windows-программы (stdcall или cdecl), регистры сохранить
exe_call:
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi
    push dword [ebp + 20]
    push dword [ebp + 16]
    push dword [ebp + 12]
    call [ebp + 8]
    lea esp, [ebp - 12]
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret
