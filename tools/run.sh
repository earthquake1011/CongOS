#!/bin/sh
# Boot CongOS in QEMU (UEFI). TEST=1: headless, exits by itself, serial on stdout. Extra args go to QEMU.
cd "$(dirname "$0")/.." && mkdir -p build/esp/EFI/BOOT && cp build/congos.efi build/esp/EFI/BOOT/BOOTX64.EFI
[ -f build/vars.fd ] || cp /usr/share/OVMF/OVMF_VARS_4M.fd build/vars.fd
[ "$TEST" ] && set -- -display none -no-reboot "$@"
exec ${TEST:+timeout ${T:-30}} qemu-system-x86_64 -machine q35 -accel kvm -cpu host -m "${MEM:-6G}" \
  -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd -drive if=pflash,format=raw,file=build/vars.fd \
  -drive format=raw,file=fat:rw:build/esp -device isa-debug-exit,iobase=0xf4 -serial stdio -net none "$@"
