#ifndef _SETJMP_H
#define _SETJMP_H
#ifdef __x86_64__
typedef long jmp_buf[8];                    /* 64 бита: rbx rbp r12-r15 rsp rip */
#else
typedef int jmp_buf[6];
#endif
int setjmp(jmp_buf b);
void longjmp(jmp_buf b, int v) __attribute__((noreturn));
#endif
