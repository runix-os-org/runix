#!/usr/bin/env python3
"""arm/prep.py — копия исходников Runix для ARM64: вместо вставок на ассемблере x86 — вызовы из arm.h.
Сами исходники (x86) не меняются. Осталась незнакомая вставка — ошибка, чтобы ничего не потерялось."""
import re, sys, os, glob
src, dst = sys.argv[1], sys.argv[2]
CLOUD = 'cloud' in sys.argv                                       # облачные машины ARM (cloud.c)
B32 = len(sys.argv) > 3 and sys.argv[3] == '32'                    # старые Pi: ARMv6
os.makedirs(dst, exist_ok=True)
A = r'__asm__\s+volatile\s*'
SKIP = {'ata.c', 'raid.c', 'idedma.c', 'ehci.c', 'gdt.c', 'paging.c', 'smp.c', 'timer.c', 'rtc.c', 'uhci.c', 'xhci.c'}                 # целиком своё — arm/hal.c
def lit(s, a, b, f, n=1):
    if a not in s: sys.exit('prep.py: %s: не нашёл: %s' % (f, a[:90]))
    return s.replace(a, b) if n == 0 else s.replace(a, b, n)
def x86_if(s):
    return s.replace('defined(__x86_64__)', '1').replace('#ifdef __x86_64__', '#if 1 /* ARM64: как 64-битный ПК */').replace('#ifndef __x86_64__', '#if 0')
def common(s):
    s = re.sub(r'unsigned long (\w+);\s*' + A + r'\("pushf; pop %0; cli"\s*:\s*"=r"\(\1\)(?:\s*::\s*"memory")?\);', r'unsigned long \1 = arm_irq_save();', s)
    s = re.sub(A + r'\("pushf; pop %0; cli"\s*:\s*"=r"\((\w+)\)(?:\s*::\s*"memory")?\);', r'\1 = arm_irq_save();', s)
    s = re.sub(A + r'\("sti"\)', 'irq_on()', s)
    s = re.sub(A + r'\("cli"\)', 'irq_off()', s)
    s = re.sub(A + r'\("cli; hlt"\)', '({ irq_off(); halt(); })', s)
    s = re.sub(A + r'\("hlt"\)', 'halt()', s)
    s = re.sub(A + r'\("pause"\)', 'arm_relax()', s)
    s = re.sub(A + r'\(""\s*:\s*:\s*:\s*"memory"\)', 'arm_barrier()', s)
    s = re.sub(A + r'\("rdtsc"\s*:\s*"=a"\((\w+)\),\s*"=d"\((\w+)\)\);', r'{ unsigned long c_ = arm_cycles(); \1 = (u32)c_; \2 = (u32)(c_ >> 32); }', s)
    def cpuid(m):
        o = re.findall(r'"=[abcd]"\(((?:[^()]|\([^()]*\))*)\)', m.group(1))
        o = [(x[1:] if x.startswith('*') else '&' + x) for x in o]
        return 'arm_cpuid(%s, %s);' % (m.group(2), ', '.join(o))
    if f == 'linux.c': s = re.sub(r'#if[^\n]*', '#if 0   /* программы Linux для ПК — только на ПК */', s, count=1)
    if CLOUD and f == 'crypto.c': s = lit(s, 'if (cc & (1u << 30)) __asm__ volatile(".byte 0x0F, 0xC7, 0xF0" : "=a"(v) : : "cc");', 'v = arm_entropy();', f)
    if f in ('task.c', 'thermal.c', 'linux.c'): s = re.sub(r'__asm__ volatile\("wrmsr"[^;]*;', '(void)0;', s)   # (4.5) регистры только у ПК: TLS программ Linux x86, охлаждение Intel
    s = s.replace('__asm__ volatile(".byte 0x0F, 0xC7, 0xF0" : "=a"(v) : : "cc");', 'v = 0;')   # (4.5) RDRAND — только у ПК
    s = re.sub(A + r'\("cpuid"\s*:\s*((?:"=[abcd]"\((?:[^()]|\([^()]*\))*\)(?:,\s*)?)+)\s*:\s*"a"\(((?:[^()]|\([^()]*\))*)\)(?:,\s*"c"\(0\))?\);', cpuid, s)
    return s
REGS = '''struct regs {                                   /* ARM64 (arm/boot.S): x0..x5 — под именами x86 */
    unsigned long eax, ebx, ecx, edx, esi, edi, x6[23], ebp, lr;
    unsigned long useresp, eip, eflags, err_code, int_no, cs, ss;
    unsigned long fp[66];                       /* q0..q31, fpsr, fpcr */
};
_Static_assert(sizeof(struct regs) == 832, "struct regs: как в arm/boot.S");
'''
REGS32 = '''struct regs {                                   /* ARMv6 (arm/boot32.S): r0..r5 — под именами x86, r11 — ebp */
    unsigned int err_code, int_no, cs, ss, fpscr, pad_, vfp[32], useresp, lr_usr;
    unsigned int eax, ebx, ecx, edx, esi, edi, x6[5], ebp, r12, lr, eip, eflags;
};
_Static_assert(sizeof(struct regs) == 224, "struct regs: как в arm/boot32.S");
'''
SVC81 = '__asm__ volatile("svc #0x81" ::: "memory"%s);' % (', "lr"' if B32 else '')
for p in sorted(glob.glob(src + '/*.c') + glob.glob(src + '/*.h') + glob.glob(src + '/*.inc')):
    f = os.path.basename(p)
    if f in SKIP:
        if os.path.exists(dst + '/' + f): os.remove(dst + '/' + f)            # от прошлой сборки
        continue
    raw = open(p, 'rb').read()
    try: s = raw.decode('utf-8')
    except UnicodeDecodeError: open(dst + '/' + f, 'wb').write(raw); continue
    if f == 'runix.h':
        s = re.sub(r'#ifdef __x86_64__\nstruct regs \{.*?#endif\n', lambda m: REGS32 if B32 else REGS, s, count=1, flags=re.S)
        s = re.sub(r'static inline unsigned int boot_mem_kb\(void\)\n\{.*?\n\}\n', 'static inline unsigned int boot_mem_kb(void) { return *(volatile unsigned int *)ARM_LOW(0x504); }\n', s, count=1, flags=re.S)
        s = re.sub(r'static inline unsigned char boot_drive\(void\)\n\{.*?\n\}\n', 'static inline unsigned char boot_drive(void) { return 0; }\n', s, count=1, flags=re.S)
        s = re.sub(r'static inline void outb\(u16.*?static inline void irq_off\(void\)[^\n]*\n', '', s, count=1, flags=re.S)
        s = lit(s, '#define RUNIX_BITS    "64-bit"', '#define RUNIX_BITS    "ARM %s-bit"' % ('32' if B32 else '64'), f)
        s = lit(s, 'typedef signed int     i32;\n', 'typedef signed int     i32;\n#include "arm.h"\n', f)
        s = re.sub(r'#define EXT_BASE .*', '#define EXT_BASE  0x8800000   /* ARM: 136 МБ (код ARM длиннее) */', s)
        s = re.sub(r'#define EXT_MAX .*', '#define EXT_MAX   0x400000', s)
    s = s.replace('"RUN6"', '"RUA3"' if B32 else '"RUA6"')                         # программы ARM64 — своя подпись
    if f == 'ext.c': s = lit(s, '#ifndef __x86_64__\nvoid cmd_runi', '#if 1   /* ARM: Руни в модуле, как в 32-битном */\nvoid cmd_runi', f)
    if f == 'aac.h': s = lit(s, '(defined(__x86_64__) || defined(__i386__))', '0', f)   # (4.7) и состояние звука — у самого декодера
    if f == 'box.c': s = lit(s, '#if defined(__x86_64__) || defined(__i386__)', '#if 0   /* ARM: коробки нет, разборщики — в модуле */', f)
    s = x86_if(s)
    s = common(s)
    if f == 'kernel.c':
        s = re.sub(A + r'\("movl (0x5\w+), %0"\s*:\s*"=r"\((\w+)\)\);', r'\2 = *(volatile u32 *)ARM_LOW(\1);', s)
        s = lit(s, '(volatile u32 *)0x508', '(volatile u32 *)ARM_LOW(0x508)', f)
        s = lit(s, '(volatile u16 *)0x40E', '(volatile u16 *)ARM_LOW(0x40E)', f)
        s = lit(s, 'Interrupts: IDT with 48 entries, PIC remapped to 32..47', 'Interrupts: ARM exception vectors', f)
        s = lit(s, 'Segments: kernel ring 0, programs ring 3, TSS', 'Processor: kernel in SVC mode, programs in user mode' if B32 else 'Processor: kernel at EL1, programs at EL0', f)
        s = lit(s, 'Timer: PIT, 100 ticks per second (IRQ 0)', 'Timer: %s, 100 ticks per second' % ('system timer, 1 MHz' if B32 else 'ARM generic timer'), f)
        s = lit(s, 'Keyboard: PS/2, US layout (IRQ 1)', 'Keyboard: serial port (pins 8 and 10, 115200)', f)
        s = lit(s, 'USB flash drive: the system is copied into memory (Live USB)', 'SD card: the system is copied into memory', f)
    if f == 'vga.c':
        s = lit(s, '(volatile u32 *)0x520', '(volatile u32 *)ARM_LOW(0x520)', f)
        s = lit(s, '(const volatile u8 *)0x3000', '(const volatile u8 *)ARM_LOW(0x3000)', f)
    if f == 'gfx.c': s = lit(s, '((const u8 *)0x2000)', '((const u8 *)ARM_LOW(0x2000))', f)
    if f == 'idt.c':
        s = re.sub(r'#if 1 /\* ARM64[^\n]*\nstruct idt_entry.*?#endif\n', '', s, count=1, flags=re.S)
        s = re.sub(r'static struct idt_entry idt\[256\];\nstatic struct idt_ptr   idtp;\n', '', s)
        s = re.sub(r'#if 1 /\* ARM64[^\n]*\nstatic void idt_set.*?#endif\n', '', s, count=1, flags=re.S)
        s = re.sub(r'void idt_init\(void\)\n\{.*?\n\}\n', 'void idt_init(void) { }\n', s, count=1, flags=re.S)
    if f == 'task.c':
        s = lit(s, 'r->eflags = 0x202;\n    r->ss = 0x10;', 'r->eflags = %s;   /* ядро, прерывания включены */' % ('0x13' if B32 else '0x5'), f)
        s = re.sub(r'#if 1 /\* ARM64[^\n]*\n(?:/\*[^\n]*\*/\n)?static void fpu_out.*?static u32 pick_next', 'static void fpu_out(struct task *t) { (void)t; }   /* дробные регистры — в кадре прерывания (boot.S) */\nstatic void fpu_in(struct task *t) { (void)t; }\nvoid fpu_kernel(u32 *was) { (void)was; }\nvoid fpu_user(const u32 *was) { (void)was; }\nstatic u32 pick_next', s, count=1, flags=re.S)
        s = re.sub(A + r'\("int \$0x81"\);', SVC81, s)
    if f == 'prog.c':
        s = re.sub(A + r'\("mov %%rsp, %%r12.*?"cc"\);', 'ret = run_on_stack_arm(top, fn, arg);', s, count=1, flags=re.S)
        s = re.sub(A + r'\("mov %%esp, %%esi.*?"cc"\);', '', s, count=1, flags=re.S)
        s = re.sub(A + r'\("mov %%cr3, %0; mov %0, %%cr3"[^;]*;', 'cr3 = 0; (void)cr3;', s)
        s = re.sub(A + r'\("mov \$0x23, %%ax[^;]*;', '', s)
        s = lit(s, '        code = enter_user64(entry, rnd_stack(), &kesp[t]);', '        arm_code_sync(PROG_BASE, n);\n        code = enter_user64(entry, rnd_stack(), &kesp[t]);', f)
        s = lit(s, 'if (n >= 8 && memcmp((void *)PROG_BASE, "RUNX", 4) == 0) {', 'if (n >= 8 && memcmp((void *)PROG_BASE, "RUNX", 4) == 0) { kprintf("This program is for a PC (x86). This Runix is for ARM.\\n"); code = 1; }\n    if (0) {', f)
    if f == 'calc.c':
        for n in ('sqrt', 'sin', 'cos', 'atan', 'ln'): s = re.sub(r'static double f_%s\(double x\) \{.*\}' % n, 'static double f_%s(double x) { return arm_%s(x); }' % (n, n), s)
        s = re.sub(r'static double f_log10\(double x\) \{.*\}', 'static double f_log10(double x) { return arm_ln(x) * 0.43429448190325182765; }', s)
        s = re.sub(r'static double f_exp2\(double x\)\n\{.*?\n\}\n', 'static double f_exp2(double x) { return arm_exp2(x); }\n', s, count=1, flags=re.S)
        s = re.sub(r'static double f_floor\(double x\)\n\{.*?\n\}\n', 'static double f_floor(double x) { return arm_floor(x); }\n', s, count=1, flags=re.S)
    if f == 'pwhash.c':
        s = lit(s, '__asm__ volatile("" : : "r"(p) : "memory");', 'arm_barrier();', f)
        s = lit(s, '__asm__ volatile("rdtsc" : "=a"(m[0]), "=d"(m[1]));', '{ unsigned long c_ = arm_cycles(); m[0] = (u32)c_; m[1] = (u32)((unsigned long long)c_ >> 32); }', f)
    if f == 'aac.c':
        for n in ('sin', 'cos', 'sqrt'): s = re.sub(r'static double f%s_\(double x\) \{.*?\}' % n, 'static double f%s_(double x) { return arm_%s(x); }' % (n, n), s)
    if f == 'thermal.c': s = re.sub(r'static u32 rdmsr_lo\(u32 m\) \{.*\}', 'static u32 rdmsr_lo(u32 m) { (void)m; return 0; }', s)
    if f == 'screen.c' and not CLOUD: s = lit(s, 'void putch(char c)\n{\n', 'void arm_console_out(char c);\nvoid putch(char c)\n{\n    if (!tw() && !putch_hook && !(putch_capture && task_current() == capture_task)) arm_console_out(c);\n', f)
    if f == 'kernel.c':
        s = lit(s, '    if (BOOT_DRIVE & 0x80) {                /* загрузились', '    int arm_sd_runix(void);\n    if (arm_sd_runix()) { boot_drive_saved = 0x80; boot_live_saved = 0; *(volatile u32 *)ARM_LOW(0x508) = 0; }   /* раздел Runix на SD-карте */\n    if (BOOT_DRIVE & 0x80) {                /* загрузились', f)
        s = lit(s, '} else if (boot_live_saved != 0x564C4443u) {', '} else if (0) {', f)
    if CLOUD and f == 'virtio.c':                                          # новый VirtIO: порядок записи в память, настоящие адреса, заголовок кадра 12 байт
        s = lit(s, '__sync_synchronize();', 'BAR();', f)
        s = lit(s, 'q->d[i].lo = (u32)(unsigned long)p; q->d[i].hi = 0;', 'q->d[i].lo = (u32)arm_pa(p); q->d[i].hi = (u32)(arm_pa(p) >> 32);', f)
        s = lit(s, 'rb[i], 10, VD_WRITE', 'rb[i], 12, VD_WRITE', f)
        s = lit(s, 'tb[i], 10, VD_NEXT', 'tb[i], 12, VD_NEXT', f)
        s = lit(s, '(int)e[1] - 10', '(int)e[1] - 12', f)
        s = lit(s, 'return go(k) && hdr[256] == 0;', 'return go(k) && (hdr[256] == 0 || (op == 4 && hdr[256] == 2));', f)   # сброса кэша у диска может не быть
    if f in ('apps.c', 'kernel.c', 'shell.c'): s = s.replace('PC speaker', 'none')
    if f == 'kernel.c': s = lit(s, 'setup = ramdisk_active();', 'setup = 0;', f)   # (4.7) установщик — для ПК, на Pi его не открываем
    if f == 'kernel.c': s = s.replace('framebuffer, VESA or UEFI', 'framebuffer, HDMI').replace('"USB: OHCI', '"USB: DWC2')
    if f == 'usb.c':                                                       # USB Pi 3 — arm/dwc2.c на месте ehci.c
        s = lit(s, 'static void usb_poll(void)', 'void usb_poll(void)', f)
        s = lit(s, '        ehci_init();', '        if (ehci_init() && arm_usb_present()) { has_kbd |= arm_usb_has(ehci_info(), "keyboard"); has_mouse |= arm_usb_has(ehci_info(), "mouse"); }', f)
        s = lit(s, '{ has_kbd = has_mouse = 1; }', '{ has_kbd |= arm_usb_has(xhci_info(), "keyboard"); has_mouse |= arm_usb_has(xhci_info(), "mouse"); }', f)   # что есть на самом деле
    if f == 'update.c': s = s.replace('"update64/"', '"update-arm%s/"' % ('32' if B32 else '-cloud' if CLOUD else '64'))   # обновления — только свои
    if f == 'fs.c' and B32:
        s = lit(s, 'p[4] != 0x7F', 'p[4] != 0x7D', f); s = lit(s, 'p[4] == 0x7F', 'p[4] == 0x7D', f)
    if f == 'kernel.c': s = s.replace('" OHCI,"', '" DWC2,"')   # (4.5) строки может уже не быть
    if f == 'ext.c': s = lit(s, '    E = h->api;\n', '    E = h->api;\n    arm_code_sync(EXT_BASE, n);\n', f)
    if CLOUD and f == 'kernel.c':
        s = lit(s, 'Keyboard: serial port (pins 8 and 10, 115200)', 'Keyboard: serial console', f)
        s = lit(s, 'SD card: the system is copied into memory', 'The system is copied into memory', f)
    left = re.sub(r'__asm__ volatile\("svc #0x81"[^;]*;', '', s)
    for m in re.finditer(r'__asm__.*', left):
        if f != 'arm.h': print('НЕ ПЕРЕВЕДЕНО %s: %s' % (f, m.group(0)[:140]))
    open(dst + '/' + f, 'w').write(s)
