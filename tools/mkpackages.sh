#!/bin/sh
# Rebuilds packages/files/*.tar.gz and the signed catalogue. The private key stays outside the repository.
cd "$(dirname "$0")/.." || exit 1
key=${CONGOS_KEY:-$HOME/.config/congos/package-signing.pem}; url=https://raw.githubusercontent.com/earthquake1011/CongOS/main/packages/files
mkdir -p packages/files build/pk
docker run --rm -v "$PWD/build/pk:/out" alpine:3.20 sh -c '
  apk add -q bash >/dev/null 2>&1; rm -rf /out/*; ver() { apk info -v 2>/dev/null | sed -n "s/^$1-\([0-9].*\)/\1/p" | head -n 1; }
  note() { d=/out/$1/usr/share/doc/$1; mkdir -p $d; shift; for p in "$@"; do echo "$p $(ver $p), unmodified binary from Alpine Linux 3.20. License: $(apk info --license $p 2>/dev/null | sed -n 2p). Source: https://git.alpinelinux.org/aports/tree/main/${p%%-*}?h=3.20-stable and https://distfiles.alpinelinux.org/distfiles/v3.20/"; done > $d/NOTICE; }
  mkdir -p /out/musl/lib /out/bash/bin /out/bash/usr/lib /out/bash/etc/terminfo/x
  cp -L /lib/ld-musl-x86_64.so.1 /out/musl/lib/; ln -s ld-musl-x86_64.so.1 /out/musl/lib/libc.musl-x86_64.so.1; note musl musl; ver musl > /out/musl.version
  cp -L /bin/bash /out/bash/bin/; cp -L /usr/lib/libreadline.so.8 /usr/lib/libncursesw.so.6 /out/bash/usr/lib/; cp -L /etc/terminfo/x/xterm-256color /out/bash/etc/terminfo/x/; note bash bash readline libncursesw; ver bash > /out/bash.version
  for p in musl bash; do tar -C /out/$p --format=ustar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner -cf /out/$p.tar . 2>/dev/null || { apk add -q tar; tar -C /out/$p --format=ustar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner -cf /out/$p.tar .; }; gzip -9n /out/$p.tar; rm -rf /out/$p; done; chown -R '"$(id -u):$(id -g)"' /out'
cp build/pk/*.tar.gz packages/files/
docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/src" -w /src congos-toolchain clang -target x86_64-linux-musl -std=gnu11 -O2 -Wall -ffreestanding -fPIC -fno-stack-protector -shared -nostdlib -fuse-ld=lld -Wl,-soname,libsndio.so.9.0 -Wl,-z,relro -Wl,-z,now -Wl,-s -o build/libsndio.so.9.0 packages/src/sndio.c || exit 1
D=build/pk/desktop; mkdir -p $D/usr/lib; cp -r packages/desktop-support/. $D/; cp build/libsndio.so.9.0 $D/usr/lib/; ln -s libsndio.so.9.0 $D/usr/lib/libsndio.so; tar -C $D --format=ustar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner -cf - . | gzip -9n > packages/files/desktop-support.tar.gz; rm -rf $D
sum() { sha256sum "packages/files/$1.tar.gz" | cut -d' ' -f1; }
{ echo "serial ${SERIAL:-$(date +%s)}"
  printf '\nname claude\nversion latest\nabout Claude Code, the AI coding assistant from Anthropic\nneeds musl bash\nkind claude\nurl %s\nplatform linux-x64-musl\nfile /usr/lib/claude/claude\nlink /usr/bin/claude\n' "${CLAUDE_URL:-https://downloads.claude.ai/claude-code-releases}"
  printf '\nname firefox\nversion latest\nabout Web browser\nneeds desktop-support\nkind alpine\npackages firefox font-noto mailcap\n'
  printf '\nname desktop-support\nversion 3\nabout Keyboard layout, sound and helpers for programs with windows\nkind tar\nurl %s/desktop-support.tar.gz\nsha256 %s\n' "${FILES_URL:-$url}" "$(sum desktop-support)"
  printf '\nname bash\nversion %s\nabout The GNU shell, for scripts that need it\nneeds musl\nkind tar\nurl %s/bash.tar.gz\nsha256 %s\n' "$(cat build/pk/bash.version)" "${FILES_URL:-$url}" "$(sum bash)"
  printf '\nname musl\nversion %s\nabout C library that lets CongOS run programs made for Linux\nkind tar\nurl %s/musl.tar.gz\nsha256 %s\n' "$(cat build/pk/musl.version)" "${FILES_URL:-$url}" "$(sum musl)"; } > "${OUT:-packages}/catalogue"
openssl pkeyutl -sign -inkey "$key" -rawin -in "${OUT:-packages}/catalogue" | xxd -p -c 64 > "${OUT:-packages}/catalogue.sig"; ls -l packages/files; cat "${OUT:-packages}/catalogue.sig"
