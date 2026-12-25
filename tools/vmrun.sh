#!/bin/sh
# Run a shell script inside CongOS without a display and print its output: tools/vmrun.sh 'commands' [qemu args]. Builds first, in its own directory.
cd "$(dirname "$0")/.." || exit 1 ; mkdir -p build
d=build/vm-$$; mkdir -p $d/esp/EFI/BOOT; trap 'rm -rf $d' EXIT; printf '%s\n' "$1" > $d/autorun; shift
flock build/lock sh -c "rm -f build/initrd.tar; ./build.sh AUTORUN=$d/autorun > $d/log 2>&1 && cp build/congos.efi $d/esp/EFI/BOOT/BOOTX64.EFI; r=\$?; rm -f build/initrd.tar; exit \$r" || { grep -E 'error' -A4 $d/log | cut -c1-240 | head -30; exit 1; }
cp /usr/share/OVMF/OVMF_VARS_4M.fd $d/vars.fd
timeout "${T:-20}" qemu-system-x86_64 -machine q35 -accel kvm -cpu host -m "${MEM:-2G}" -smp "${SMP:-4}" -display none -no-reboot -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd \
  -drive if=pflash,format=raw,file=$d/vars.fd -drive format=raw,snapshot=on,file=fat:$d/esp -device isa-debug-exit,iobase=0xf4 -netdev user,id=n -device ${NIC:-virtio-net-pci},netdev=n -serial file:$d/out "$@" > $d/qemu 2>&1
sed -n '/CongOS kernel/,$p' $d/out | grep -avE '^(CongOS kernel|start:|smp:|ps2:|pci:|mem:|fb:|eth0:|net: eth0 link)'; grep -aq 'autorun: exit' $d/out || { echo "DID NOT FINISH"; tail -n 3 $d/out $d/qemu; exit 1; }
