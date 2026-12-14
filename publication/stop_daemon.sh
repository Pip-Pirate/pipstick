#!/bin/sh
# PipBT-Daemon stoppen (nur einzeln aufrufen, nicht in Compound-Befehlen mit btprobe-Wort!)
for d in /proc/[0-9]*; do
  [ -r "$d/cmdline" ] || continue
  cmd=$(tr '\0' ' ' < "$d/cmdline")
  case "$cmd" in
    *pipbt-daemon.sh*|*btprobe\ hid*|*btprobe\ both*|*btprobe\ pad*)
      echo "KILL ${d#/proc/} $cmd"; kill ${d#/proc/} ;;
  esac
done
echo DAEMON_GESTOPPT
