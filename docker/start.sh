#!/bin/sh
# Web page on 6080 (docker/index.html, which uses noVNC). Its WebSocket on 5700 is webrelay, which only serves pages of this computer and joins them to the screen and to copied text.
set -e
web=/usr/share/novnc; [ -d $web ] || web=/usr/share/webapps/novnc
cp /index.html $web/index.html
busybox-extras httpd -p 6080 -h $web
code=$(ls /usr/share/OVMF/OVMF_CODE*.fd /usr/share/ovmf/OVMF_CODE*.fd /usr/share/ovmf/bios.bin 2>/dev/null | head -1)
if [ -w /dev/kvm ]; then accel="-accel kvm -cpu host"; else accel="-accel tcg,thread=multi -cpu max"; echo "No /dev/kvm: running in slow emulation mode."; fi
disk=/data/congos.img; [ -f $disk ] || { truncate -s "${CONGOS_DISK:-8G}" $disk.new && mkcongfs $disk.new && mv $disk.new $disk; }   # sparse: takes space only as files are added
webrelay 5700 /run/vnc.sock /run/clip.sock $CONGOS_HOST &    # CONGOS_HOST: another host name the page may be opened under
echo "CongOS: open http://localhost:6080"
exec qemu-system-x86_64 -machine q35 $accel -m "${CONGOS_MEM:-2G}" -smp "${CONGOS_CPUS:-4}" -drive if=pflash,format=raw,readonly=on,file="$code" \
  -drive format=raw,snapshot=on,file=fat:/congos -netdev user,id=n -device virtio-net-pci,netdev=n -drive if=none,id=d,format=raw,file=$disk,discard=unmap -device nvme,drive=d,serial=congos -device qemu-xhci -device usb-kbd -device usb-tablet \
  -display none -vnc unix:/run/vnc.sock -chardev socket,id=clip,path=/run/clip.sock,server=on,wait=off -device virtio-serial-pci -device virtconsole,chardev=clip -serial stdio -monitor none
