#!/bin/sh
# PipBT-Daemon: Maus + Tastatur gleichzeitig verbunden halten (vereint, Modus both).
while true; do
  /usr/local/bin/btprobe both > /tmp/bthid.log 2>&1
  sleep 2
done
