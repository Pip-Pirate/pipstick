#!/bin/sh
### PipSticK HDMI-CEC Autostart -------------------------------------------
# Von Pip, fuer Alex (und neugierige Kollegen):
# Dieses Script startet den CEC-Daemon auf dem FireTV-Stick und merkt
# sich, an welchem HDMI-Port der Stick haengt.
#
# Der Trick: Beim Start liest cec_reader die physikalische HDMI-Adresse
# des Fernsehers aus (z.B. 0x1000 = HDMI 1, 0x2000 = HDMI 2) und schickt
# sein "Active Source" an genau diesen Port. Frueher war hier fest "2"
# eingetragen - damit ist der Stick an jedem Fernseher erst mal auf
# HDMI 2 gesprungen. Jetzt geht er immer an den echten Port.
#
# Ergebnis landet in /root/cec-tv.txt. USB-Gadget-Zustand ebenso.
# Start: /usr/local/bin/cec-start.sh  (laeuft auch aus rc.local)
# -------------------------------------------------------------------------
LOG=/var/log/cec_reader.log
STATUS=/root/cec-tv.txt
PIDFILE=/run/cec_reader.pid
BIN=/mnt/cache/cec/cec_reader
PORTFILE=/root/cec-port.txt
PORT=$(cat "$PORTFILE" 2>/dev/null | head -1 | tr -cd '0-9')
case "$PORT" in 1|2|3|4|5|6|7|8|9|1[0-5]) ;; *) PORT=1 ;; esac

[ -x "$BIN" ] || { echo "cec_reader fehlt: $BIN" >&2; exit 1; }

if [ -f "$PIDFILE" ] && kill -0 "$(cat "$PIDFILE")" 2>/dev/null; then
    echo "cec_reader laeuft schon (PID $(cat "$PIDFILE"))"
    exit 0
fi
rm -f "$PIDFILE"

nohup "$BIN" 0 "$PORT" >>"$LOG" 2>&1 &
echo $! > "$PIDFILE"
# Dem Reader kurz Zeit geben, den Port vom TV zu lernen (Active Source),
# dann den gelernten Wert fuer die Statusdatei uebernehmen.
for w in 1 2 3 4 5 6 7 8 9 10 11 12; do
    grep -aq "LEARN_PORT" "$LOG" 2>/dev/null && break
    sleep 1
done
NEWP=$(cat "$PORTFILE" 2>/dev/null | head -1 | tr -cd '0-9')
case "$NEWP" in 1|2|3|4|5|6|7|8|9|1[0-5]) PORT=$NEWP ;; esac

PHYS=$(grep -a "GET_CECADDR " "$LOG" 2>/dev/null | tail -1 | sed -n 's/.*phys16=0x\([0-9a-fA-F]*\).*/\1/p')
USB=$(cat /sys/class/udc/*/state 2>/dev/null | head -1)

{
    echo "PipSticK haengt an HDMI-Port $PORT (aus $PORTFILE; HAL-phys roh 0x${PHYS:-????})"
    echo "USB-Gadget: ${USB:-nicht angeschlossen}"
    echo "Datum: $(date -u '+%Y-%m-%d %H:%M UTC' 2>/dev/null)"
} > "$STATUS"

echo "CEC laeuft (PID $(cat "$PIDFILE")), TV-Port: ${PORT:-?}, USB: ${USB:-?}"
cat "$STATUS"
