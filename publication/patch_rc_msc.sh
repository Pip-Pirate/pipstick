#!/bin/sh
if grep -q "pip-msc\|PIPDATA) fuer LG" /etc/rc.local; then echo SCHON_DRIN; exit 0; fi
awk 'BEGIN{done=0} /^exit 0/{if(!done){while((getline line < "/tmp/pip-msc.snippet")>0) print line; done=1}} {print}' /etc/rc.local > /tmp/rc.local.new
cat /tmp/rc.local.new > /etc/rc.local
chmod +x /etc/rc.local
echo MSC_EINGEFUEGT
grep -A2 "Pip-USB-Laufwerk" /etc/rc.local | head -4
