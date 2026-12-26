# CongOS

A small, fast operating system for x86-64 laptops, written from scratch: its own UEFI loader, kernel, drivers, network stack, C runtime, shell and desktop. The whole system is one `.efi` file of about 1.2 MB.

The kernel is not Linux and contains no Linux code. It implements the Linux system call interface, so that existing Linux programs can run on it.

**Status: early test version.** It runs in a virtual machine and has started on one real laptop so far, an MSI Modern 14 with a Ryzen 5 5500U. Files are saved on CongFS, a crash-safe file system kept in one image file. Programs come from `install NAME`, over the system's own TLS 1.3 client, from a signed catalogue; `install claude` gets Claude Code, `install firefox` a current Firefox, and any other name is looked up in the signed Alpine Linux archive. `git` always works: its first use installs it. Programs with windows run through a small Wayland bridge. Wi-Fi works on MediaTek MT7921 chips with WPA2 (AES) networks: choose a network in Settings or with the `wifi` command. Passwords are remembered unencrypted in a file. Sound works on Intel-style HD Audio (`play` plays WAV files; other programs use the OSS interface at `/dev/dsp`). Mouse and keys work as on Windows: right-click menus, a selection frame, drag and drop, F2, and Delete to the Recycle Bin. CongOS can build itself: `sh tools/inside.sh` in its own source, then `system try` starts the result, and the built-in system comes back if that one fails (see `CLAUDE.md`). On Renoir and Lucienne chips (tried on the Ryzen 5 5500U only) the graphics chip draws for programs through Mesa, decodes H.264, HEVC and VP9, and copies the pictures of such programs to the screen; Firefox uses all of it. This driver is new; the desktop itself is drawn by the processor, and other chips do without. Real power-saving sleep is not implemented. Firefox runs with its own process sandbox: the kernel has system call filters (seccomp), capabilities, and user, process, network and IPC namespaces. Mount namespaces do not exist yet, so GTK's image loader still runs without one.

## Try it

On Linux with Docker and KVM:

    docker run --rm --device /dev/kvm -v congos-data:/data -p 127.0.0.1:6080:6080 -p 127.0.0.1:5700:5700 hmc1011/congos

Then open http://localhost:6080. From a checkout, `docker compose up --build` does the same.

Text copied in CongOS also goes to your computer's clipboard, or waits behind the Copy button if you have not just pressed something in the page. In the terminal, select with the mouse (double click takes a whole word or link, Shift+drag works in programs that use the mouse) and press Ctrl+Shift+C. Programs in CongOS cannot read your computer's clipboard. The page must be opened as `localhost` or by address; `-e CONGOS_HOST=name` allows one other name.

Shortcuts: Super or Alt twice shows all windows with search, Super+Enter a terminal, Super+E files, Super+S search, Super+Shift+S or Print Screen a screenshot, Alt+Tab the other windows, Ctrl+Shift or Super+Space switches Vietnamese Telex input.

## Build and test

Only Docker is needed to build; the tests also need QEMU, OVMF and KVM on the host.

    ./build.sh                       # produces build/congos.efi
    tools/test.sh                    # self-test on 1, 2 and 12 CPUs
    tools/vmrun.sh 'ls /; free'      # run commands in a headless VM
    tools/gui.py shot:desktop        # take a screenshot
    tools/crash.py                   # power-failure test of the file system
    tools/ext4test.py                # checks that nothing outside the image file is ever written
    tools/fsck.py IMAGE -l           # independent CongFS checker
    tools/cryptotest.py              # compares the cryptography with OpenSSL
    tools/tlstest.py                 # broken and forged certificates, altered traffic
    tools/httptest.py                # reused, stale and cut connections, lengths that lie
    tools/installtest.py             # install with cut lines, altered packages, a kill and a power cut
    node tools/webtest.js IMAGE      # the container's page: screen, copying to the host, other web sites are refused (needs Chrome)
    tools/uilat.sh                   # delays of the desktop while programs attack it
    tools/mockapi.py PORT            # scripted API for testing Claude Code offline

## On a laptop

`sudo tools/install-partition.sh --check` shows what an installation next to Windows and Linux would do; without `--check` it does it, and `--remove` undoes it. It cuts 20 GB from the end of an NTFS partition named DATA, gives CongOS its own partition there, signs it for Secure Boot and adds it to the computer's boot list, right after the system that starts by default. Back up first. CongOS never writes outside its own partition. The script is in Vietnamese. It has been tested in a virtual machine only.

## Layout

| Path | Contents |
|---|---|
| `boot/` | UEFI loader |
| `kernel/` | Kernel and drivers |
| `user/lib/` | User runtime, graphics, window protocol, image decoders |
| `user/bin/` | Desktop, applications, shell, tools |
| `packages/` | Signed package catalogue used by `install` |
| `rootfs/` | Files copied into the system image (fonts, see `rootfs/usr/fonts/LICENSE`; MediaTek's unmodified Wi-Fi firmware, see `rootfs/lib/firmware/mediatek/LICENCE`; AMD's unmodified graphics firmware, see `rootfs/lib/firmware/amdgpu/LICENSE`) |
| `tools/wifitest.c`, `tools/wpatest.py` | Run the Wi-Fi driver against a simulated chip and router, and compare its WPA2 cryptography with OpenSSL |
