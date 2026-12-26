# Runs inside the congos-toolchain image; use ./build.sh from the host.
B := build
KSRC := $(wildcard kernel/*.c)
KOBJ := $(KSRC:kernel/%.c=$(B)/k/%.o) $(B)/k/entry.o
KFLAGS := -target x86_64-unknown-none-elf -std=gnu11 -O2 -g -ffreestanding -fno-stack-protector -fno-pic -mcmodel=kernel \
  -mno-red-zone -mgeneral-regs-only -fno-omit-frame-pointer -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -Wno-missing-field-initializers -MMD $(if $(GPULAB),-DGPULAB)
all: $(B)/congos.efi
$(B)/k/%.o: kernel/%.c ; @mkdir -p $(@D); clang $(KFLAGS) -c $< -o $@
$(B)/k/%.o: kernel/%.S ; @mkdir -p $(@D); clang $(KFLAGS) -c $< -o $@
$(B)/kernel.elf: $(KOBJ) kernel/kernel.ld ; ld.lld -T kernel/kernel.ld -z max-page-size=4096 --no-relax -o $@.dbg $(KOBJ) && llvm-strip -g $@.dbg -o $@
UFLAGS := -target x86_64-linux-none -std=gnu11 -O2 -ffreestanding -fno-builtin-printf -fno-stack-protector -fno-pic -fomit-frame-pointer -march=x86-64-v3 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -Wno-missing-field-initializers -MMD $(if $(FAKEWIFI),-DFAKEWIFI)
APPLETS = $(shell sed -n 's/.*names\[\] = "\([^"]*\)".*/\1/p' user/bin/box.c)
UBIN := $(patsubst user/bin/%.c,$(B)/root/bin/%,$(wildcard user/bin/*.c))
ULIB := $(patsubst user/lib/%.c,$(B)/u/lib/%.o,$(wildcard user/lib/*.c))
$(B)/u/%.o: user/%.c ; @mkdir -p $(@D); clang $(UFLAGS) -c $< -o $@
$(B)/root/bin/%: $(B)/u/bin/%.o $(B)/ulib.a ; @mkdir -p $(@D); ld.lld -static --gc-sections -s -z noseparate-code -o $@ $^
$(B)/ulib.a: $(ULIB) ; rm -f $@; llvm-ar rcs $@ $^
.PRECIOUS: $(B)/u/%.o
$(B)/initrd.tar: $(UBIN) $(shell find rootfs -type f) ; rm -rf $(B)/stage; cp -a rootfs $(B)/stage; cp -a $(B)/root/. $(B)/stage/; for a in $(APPLETS); do ln -sf box $(B)/stage/bin/$$a; done; $(if $(SELFTEST),touch $(B)/stage/etc/selftest,rm -f $(B)/stage/bin/systest); rm -f $(B)/stage/bin/mkcongfs $(B)/stage/bin/ctest $(B)/stage/bin/webrelay; $(if $(HOG),true,rm -f $(B)/stage/bin/memhog); $(if $(AUTORUN),true,rm -f $(B)/stage/bin/fstest $(B)/stage/bin/nettest $(B)/stage/bin/uilat); $(if $(AUTORUN),cp $(AUTORUN) $(B)/stage/etc/autorun;) tar --format=ustar --owner=0 --group=0 -C $(B)/stage -cf $@ .
-include $(shell find $(B)/u -name '*.d' 2>/dev/null)
$(B)/blob.o: boot/blob.S $(B)/kernel.elf $(B)/initrd.tar ; clang -target x86_64-unknown-windows -c $< -o $@
$(B)/loader.o: boot/loader.c boot/efi.h boot/bootinfo.h ; clang -target x86_64-unknown-windows -std=gnu11 -O2 -ffreestanding -fshort-wchar -mno-red-zone -mno-stack-arg-probe -mgeneral-regs-only -Wall -c $< -o $@
$(B)/congos.efi: $(B)/loader.o $(B)/blob.o ; lld-link /include:sbat /subsystem:efi_application /entry:efi_main /nodefaultlib /out:$@ $^
-include $(KOBJ:.o=.d)
