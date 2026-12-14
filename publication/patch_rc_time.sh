#!/bin/sh
if grep -q "pip-time" /etc/rc.local; then echo SCHON_DRIN; exit 0; fi
awk -v ins="$(cat /tmp/pip-time.snippet)" 'BEGIN{done=0} /^mknod_missing\(\)/{if(!done){print ins; done=1}} {print}' /etc/rc.local > /tmp/rc.local.new
cat /tmp/rc.local.new > /etc/rc.local
chmod +x /etc/rc.local
echo EINGEFUEGT
grep -A4 "Pip-Uhr" /etc/rc.local
