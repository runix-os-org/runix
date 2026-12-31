# par КОМАНДА... : собирать по три файла сразу; par_wait: дождаться всех, при ошибке — остановить сборку
PARF=$(mktemp -u /tmp/runix-par.XXXXXX)
par() {
    while [ $(jobs -rp | wc -l) -ge 3 ]; do sleep 0.03; done
    ( "$@" || { echo "ОШИБКА: ${*: -4}"; : > "$PARF"; } ) &
}
par_wait() { wait; if [ -e "$PARF" ]; then rm -f "$PARF"; exit 1; fi; }
