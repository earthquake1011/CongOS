#!/bin/sh
# Build, then run the kernel self-test on 1, 2 and 12 CPUs in parallel. Fails if any run does not pass.
cd "$(dirname "$0")/.." || exit 1 ; mkdir -p build
e=build/test-esp; mkdir -p $e/EFI/BOOT; flock build/lock sh -c "rm -f build/initrd.tar; ./build.sh SELFTEST=1 > build/log.txt 2>&1 && cp build/congos.efi $e/EFI/BOOT/BOOTX64.EFI; r=\$?; rm -f build/initrd.tar; exit \$r" || { grep -E 'error|warning' -A5 build/log.txt | head -40; echo "BUILD FAILED"; exit 1; }
grep -E 'warning' -A5 build/log.txt | head -20
rc=0
for n in ${CPUS:-1 2 12}; do
  cp /usr/share/OVMF/OVMF_VARS_4M.fd build/vars$n.fd
  timeout "${T:-30}" qemu-system-x86_64 -machine q35 -accel kvm -cpu host -m "${MEM:-2G}" -smp $n -display none -no-reboot \
    -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd -drive if=pflash,format=raw,file=build/vars$n.fd \
    -drive format=raw,snapshot=on,file=fat:$e -device isa-debug-exit,iobase=0xf4 -net none "$@" -serial file:build/serial$n.txt >build/qemu$n.txt 2>&1 &
done
wait
for n in ${CPUS:-1 2 12}; do
  echo "== $n CPU"; grep -a -A200 'CongOS kernel' build/serial$n.txt || { echo "no kernel output"; tail -3 build/qemu$n.txt; }
  grep -aq 'SELFTEST PASS' build/serial$n.txt || { echo "FAILED on $n CPU"; rc=1; }
done
exit $rc
