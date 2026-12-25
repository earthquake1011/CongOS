.section .rdata,"dr"
.globl kernel_start, kernel_end, initrd_start, initrd_end
.balign 4096
kernel_start: .incbin "build/kernel.elf"
kernel_end:
.balign 4096
initrd_start: .incbin "build/initrd.tar"
initrd_end:
.balign 4096
