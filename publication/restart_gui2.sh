#!/bin/sh
mv /tmp/pipgui.new /usr/local/bin/pipgui
chmod +x /usr/local/bin/pipgui
for d in /proc/[0-9]*; do
  exe=$(readlink $d/exe 2>/dev/null)
  case "$exe" in
    *pipgui*) echo "KILL_ALT ${d#/proc/} $exe"; kill ${d#/proc/} ;;
  esac
done
sleep 1
: > /tmp/pipgui.keys
setsid /usr/local/bin/pipgui >>/tmp/pipgui.log 2>&1 </dev/null &
sleep 3
tail -10 /tmp/pipgui.log
for d in /proc/[0-9]*; do
  exe=$(readlink $d/exe 2>/dev/null)
  case "$exe" in *pipgui*) echo "GUI_NEU_LAEUFT ${d#/proc/}";; esac
done
