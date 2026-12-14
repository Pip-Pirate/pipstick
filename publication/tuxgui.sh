#!/bin/sh
# Pip-TUXgui wie startx: startet die TUXgui, wenn sie nicht laeuft.
if pidof pipgui >/dev/null 2>&1 || pgrep -x pipgui >/dev/null 2>&1; then
  echo "TUXgui laeuft schon - F1 = Menue, Zum Terminal = zurueck hierher."
  exit 0
fi
exec /usr/local/bin/pipgui
