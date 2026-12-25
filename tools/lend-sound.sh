#!/bin/bash
# Lends the laptop's sound chip to a CongOS virtual machine, which plays a quiet test tone, then gives it back to Linux. Linux is silent meanwhile.
#   tools/lend-sound.sh build     (once, without sudo)      sudo tools/lend-sound.sh
set -u; here="$(cd "$(dirname "$0")/.." && pwd)"; dev=0000:03:00.6; sys=/sys/bus/pci/devices/$dev; out="$here/build/sound-test.txt"; efi="$here/build/sound-test.efi"
if [ "${1:-}" = build ]; then cd "$here" && mkdir -p build && printf 'sleep 1\nplay -volume 30\nplay -volume\nplay -tone 440 4\nplay -volume\nplay -tone 660 12\nplay -volume\n' > build/sound.autorun
  exec flock build/lock sh -c 'rm -f build/initrd.tar; ./build.sh AUTORUN=build/sound.autorun > build/log.txt 2>&1 && cp build/congos.efi build/sound-test.efi; r=$?; rm -f build/initrd.tar; ./build.sh > build/log.txt 2>&1 && exit $r'; fi
[ "$(id -u)" = 0 ] || { echo "cần chạy bằng sudo"; exit 1; }; [ -f "$efi" ] || { echo "hãy chạy trước: tools/lend-sound.sh build"; exit 1; }
[ "$(cat $sys/vendor):$(cat $sys/device)" = 0x1022:0x15e3 ] || { echo "không thấy chip âm thanh ở $dev"; exit 1; }; [ "$(ls $sys/iommu_group/devices | wc -l)" = 1 ] || { echo "chip không nằm riêng nhóm IOMMU, dừng"; exit 1; }
tmp=$(mktemp -d); back() { trap - EXIT INT TERM HUP; echo "Trả âm thanh lại cho Mint..."; [ -e $sys/driver ] && echo $dev > $sys/driver/unbind; echo > $sys/driver_override; echo $dev > /sys/bus/pci/drivers_probe; rm -rf "$tmp"; [ -f "$out" ] && chown --reference="$here/README.md" "$out"; sleep 1; [ "$(basename "$(readlink $sys/driver)")" = snd_hda_intel ] && echo "Xong. Nếu Mint chưa có tiếng, đợi vài giây hoặc mở lại chương trình đang phát." || echo "Âm thanh chưa trở lại: hãy khởi động lại máy."; }
trap back EXIT; trap 'exit 1' INT TERM HUP
mkdir -p "$tmp/esp/EFI/BOOT"; cp "$efi" "$tmp/esp/EFI/BOOT/BOOTX64.EFI"; cp /usr/share/OVMF/OVMF_VARS_4M.fd "$tmp/vars.fd"; modprobe vfio-pci
echo "Mượn chip âm thanh khoảng 20 giây. Hãy nghe: 4 giây nốt thấp, rồi 12 giây nốt cao. Trong nốt cao, thử cắm hoặc rút tai nghe."; [ -e $sys/driver ] && echo $dev > $sys/driver/unbind; echo vfio-pci > $sys/driver_override; echo $dev > /sys/bus/pci/drivers_probe
timeout 40 qemu-system-x86_64 -machine q35 -accel kvm -cpu host -m 1G -smp 2 -display none -no-reboot -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd -drive if=pflash,format=raw,file="$tmp/vars.fd" \
  -drive format=raw,snapshot=on,file=fat:"$tmp/esp" -device vfio-pci,host=$dev -net none -serial file:"$out" > "$tmp/qemu" 2>&1; { echo "--- qemu"; cat "$tmp/qemu"; } >> "$out"; grep -aE 'sound|volume|output|play|PANIC|vfio' "$out" | head -n 20
