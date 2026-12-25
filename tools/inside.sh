#!/bin/sh
# Builds CongOS inside CongOS. The first run installs the compiler (about 200 MB to download). See CLAUDE.md for what to do with the result.
cd "$(dirname "$0")/.." || exit 1
grep -q congos /proc/version || { echo "This is for CongOS itself. On Linux use ./build.sh"; exit 1; }
need=; for t in clang:clang ld.lld:lld llvm-strip:llvm make:make bash:bash; do which "${t%%:*}" > /dev/null 2>&1 || need="$need ${t#*:}"; done
if [ -n "$need" ]; then echo "Installing:$need"; install $need tar || exit 1; fi
make --jobserver-style=pipe -j"$(grep -c ^processor /proc/cpuinfo)" SHELL=/bin/bash build/kernel.elf build/initrd.tar || exit 1
echo; echo "Built. Try one program:   build/root/bin/NAME"; echo "Try the whole system:     system try build/kernel.elf build/initrd.tar   (restarts CongOS, save your work first)"
