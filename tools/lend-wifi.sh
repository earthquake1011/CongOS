#!/bin/bash
# Lends the laptop's Wi-Fi chip to a CongOS virtual machine for one test, then gives it back to Linux.
# Linux has no Wi-Fi meanwhile. The chip is returned after at most SECONDS (default 40), also after errors or Ctrl+C.
#   sudo tools/lend-wifi.sh [--speed] [SECONDS]
# --speed downloads the same file three times under Linux and under CongOS and compares. Build its image first: tools/wifi-speed.sh
# It asks for the password of the network Linux is using now, so that CongOS can join it. The password goes to the virtual machine through a
# pipe: it is not shown, not written to a file and not visible in the list of processes. Without a password CongOS only lists the networks.
set -u; here="$(cd "$(dirname "$0")/.." && pwd)"; dev=0000:01:00.0; sys=/sys/bus/pci/devices/$dev; efi=congos; [ "${1:-}" = --speed ] && { efi=wifi-speed; shift; }; t=${1:-40}; out="$here/build/wifi-test.txt"
[ "$(id -u)" = 0 ] || { echo "cần chạy bằng sudo"; exit 1; }; [[ $t =~ ^[0-9]+$ ]] && [ "$t" -le 120 ] || { echo "thời gian tối đa 120 giây"; exit 1; }
[ "$(cat $sys/vendor):$(cat $sys/device)" = 0x14c3:0x0608 ] || { echo "không thấy chip WiFi MT7921 ở $dev"; exit 1; }
[ "$(ls $sys/iommu_group/devices | wc -l)" = 1 ] || { echo "chip không nằm riêng nhóm IOMMU, dừng"; exit 1; }
[ -f "$here/build/$efi.efi" ] || { echo "thiếu build/$efi.efi, hãy chạy tools/wifi-speed.sh trước"; exit 1; }
ssid=$(iw dev 2>/dev/null | sed -n 's/^[[:space:]]*ssid //p' | head -n 1); pass=
if [ -n "$ssid" ]; then IFS= read -rsp "Mật khẩu WiFi của \"$ssid\" (không hiện chữ khi gõ; để trống nếu chỉ muốn quét): " pass; echo; fi
tmp=$(mktemp -d); back() { trap - EXIT INT TERM HUP; echo "Trả WiFi lại cho Mint..."; [ -e $sys/driver ] && echo $dev > $sys/driver/unbind; echo > $sys/driver_override; echo 1 > $sys/reset 2>/dev/null; modprobe mt7921e; echo $dev > /sys/bus/pci/drivers_probe; rm -rf "$tmp"; [ -f "$out" ] && chown --reference="$here/README.md" "$out"; sleep 1; [ "$(basename "$(readlink $sys/driver)")" = mt7921e ] && echo "Xong, WiFi sẽ tự kết nối lại." || echo "WiFi chưa trở lại: hãy khởi động lại máy."; }
trap back EXIT; trap 'exit 1' INT TERM HUP
mkdir -p "$tmp/esp/EFI/BOOT"; cp "$here/build/$efi.efi" "$tmp/esp/EFI/BOOT/BOOTX64.EFI"; cp /usr/share/OVMF/OVMF_VARS_4M.fd "$tmp/vars.fd"; modprobe vfio-pci
url="https://speed.cloudflare.com/__down?bytes=30000000"
[ $efi = wifi-speed ] && { echo "Đo trên Mint..."; iw dev | awk '$1=="Interface"{print $2}' | while read -r i; do iw dev "$i" link; done | grep -E "bitrate|signal"; for n in 1 2 3; do curl -s -o /dev/null -m 25 -w 'Mint: %{speed_download} B/s\n' "$url"; done; }
echo "Mượn chip WiFi trong tối đa $t giây..."; [ -e $sys/driver ] && echo $dev > $sys/driver/unbind; echo vfio-pci > $sys/driver_override; echo $dev > /sys/bus/pci/drivers_probe
exec 3< <([ -z "$pass" ] || printf '%s\n%s\n' "$ssid" "$pass"); pass=
timeout "$t" qemu-system-x86_64 -machine q35 -accel kvm -cpu host -m 2G -smp 4 -display none -no-reboot -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd -drive if=pflash,format=raw,file="$tmp/vars.fd" \
  -drive format=raw,snapshot=on,file=fat:"$tmp/esp" -device vfio-pci,host=$dev -net none -fw_cfg name=opt/congos/wifi,file=/dev/fd/3 -serial file:"$out" > "$tmp/qemu" 2>&1; { echo "--- qemu"; cat "$tmp/qemu"; } >> "$out"; grep -aE 'wifi|net:|PANIC|vfio|speed|reply|MB/s' "$out" | head -n 90
