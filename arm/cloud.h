/* arm/cloud.h — что загрузчик UEFI (cloudboot.c) рассказывает ядру об облачной машине */
#ifndef RUNIX_CLOUD_H
#define RUNIX_CLOUD_H
#define CLOUD_MAGIC 0x44554F4C43585255ULL                 /* "URXCLOUD" */
#define CLOUD_TOP   (16u << 20)                           /* верхние 16 МБ куска: сведения и временные таблицы страниц */
struct cloud_info {
    unsigned long long magic, base;                       /* base — где кусок памяти на самом деле (у ядра он с нуля) */
    unsigned long long uart, gicd, gicc, gicr, ecam, fb, epoch;
    unsigned int mem_mb, uart_kind, uart_step;            /* 0 — PL011, 1 — 16550; шаг регистров */
    unsigned int gic_ver, gicr_len, bus0, bus1, fb_w, fb_h, fb_pitch, psci_hvc, timer_irq, ram_mb, cpus;
    unsigned long long seed[8];                           /* случайные числа прошивки и дрожание времени */
};
#endif
