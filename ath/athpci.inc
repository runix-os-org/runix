/* athpci.inc — разбудить карту и выключить дрёму PCIe (общее для ath5k и ath9k); нужна static struct pci_device pdev */
/* ---- шина PCIe: карту разбудить (D0) и запретить "дрёму" L0s/L1 ----
   Linux (ath5k/pci.c): "L0s needs to be disabled on all ath5k cards" — иначе приём зависает.
   Сначала у карты, потом у моста, за которым она стоит. */
static void no_aspm(struct pci_device *p, const char *who)
{
    int c = pci_find_capability(p, PCI_CAP_ID_EXP);
    if (!c) return;
    u16 lc; pci_read_config_word(p, c + 0x10, &lc);
    if (lc & 3) { pci_write_config_word(p, c + 0x10, lc & ~3); ath_dbg("" DRV ": %s PCIe power saving off (was %d)", who, lc & 3); }
}
static void wake_card(void)
{
    int c = pci_find_capability(&pdev, 1);                  /* управление питанием */
    if (c) {
        u16 pm; pci_read_config_word(&pdev, c + 4, &pm);
        if (pm & 3) { ath_dbg("" DRV ": the card slept (D%d), waking it", pm & 3); pci_write_config_word(&pdev, c + 4, pm & ~3); sleep_ms(20); }
    }
    no_aspm(&pdev, "card");
    if (!pdev.bus) return;
    for (int b = 0; b < pdev.bus; b++)
        for (int df = 0; df < 256; df++) {
            struct pci_device br = { .bus = b, .devfn = df };
            u32 v = ath_pci_rd(&br, 0);
            if ((v & 0xFFFF) == 0xFFFF || !v) { if (!(df & 7)) df += 7; continue; }
            if ((ath_pci_rd(&br, 0x0C) >> 16 & 0x7F) == 1 && (int)(ath_pci_rd(&br, 0x18) >> 8 & 0xFF) == pdev.bus) { no_aspm(&br, "bridge"); return; }
            if (!(df & 7) && !(ath_pci_rd(&br, 0x0C) & 0x800000)) df += 7;
        }
}

