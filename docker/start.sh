#!/bin/sh
# Web page on 6080 (noVNC), its websocket on 5700.
set -e
web=/usr/share/novnc; [ -d $web ] || web=/usr/share/webapps/novnc
printf '<!doctype html><title>CongOS</title><meta http-equiv="refresh" content="0;url=vnc_lite.html?port=5700&path=&scale=true">' > $web/index.html
busybox-extras httpd -p 6080 -h $web
code=$(ls /usr/share/OVMF/OVMF_CODE*.fd /usr/share/ovmf/OVMF_CODE*.fd /usr/share/ovmf/bios.bin 2>/dev/null | head -1)
if [ -w /dev/kvm ]; then accel="-accel kvm -cpu host"; else accel="-accel tcg,thread=multi -cpu max"; echo "No /dev/kvm: running in slow emulation mode."; fi
echo "CongOS: open http://localhost:6080"
exec qemu-system-x86_64 -machine q35 $accel -m "${CONGOS_MEM:-2G}" -smp "${CONGOS_CPUS:-4}" -drive if=pflash,format=raw,readonly=on,file="$code" \
  -drive format=raw,snapshot=on,file=fat:/congos -netdev user,id=n -device virtio-net-pci,netdev=n -device qemu-xhci -device usb-kbd -device usb-tablet \
  -display none -vnc 0.0.0.0:0,websocket=5700 -serial stdio -monitor none
