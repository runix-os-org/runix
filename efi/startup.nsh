@echo -off
for %i in fs0 fs1 fs2 fs3 fs4 fs5
  if exist %i:\RUNIX.TXT then
    %i:
    \EFI\BOOT\BOOTX64.EFI
  endif
endfor
