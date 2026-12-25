#!/bin/sh
# Builds build/wifi-speed.efi: a CongOS that waits for the network, measures delay and download speed, and switches itself off.
# Used by: sudo tools/lend-wifi.sh --speed 90
cd "$(dirname "$0")/.." && mkdir -p build && cat > build/speed.autorun <<'X'
i=0
while [ $i -lt 40 ]; do i=$((i+1)); sleep 1; ping one.one.one.one > /tmp/p 2>/dev/null && grep -q ms /tmp/p && break; done
echo "speed: after $i tries"; cat /tmp/p
for n in 1 2 3; do fetch "https://speed.cloudflare.com/__down?bytes=30000000" /tmp/x 2>&1 | tr '\r' '\n' | tail -n 1; rm -f /tmp/x; done
sleep 5; echo "speed: done"
X
exec flock build/lock sh -c 'rm -f build/initrd.tar; ./build.sh AUTORUN=build/speed.autorun > build/log.txt 2>&1 && cp build/congos.efi build/wifi-speed.efi; r=$?; rm -f build/initrd.tar; ./build.sh > build/log.txt 2>&1 && exit $r'
