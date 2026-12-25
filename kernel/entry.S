.section .text.boot,"ax"
.globl _start
_start:
    lea boot_stack_top(%rip), %rsp
    xor %ebp, %ebp
    call kmain
1:  hlt
    jmp 1b

.text
.globl switch_to              // switch_to(u64 *save_rsp, u64 load_rsp)
switch_to:
    push %rbx; push %rbp; push %r12; push %r13; push %r14; push %r15
    mov %rsp, (%rdi)
    mov %rsi, %rsp
    pop %r15; pop %r14; pop %r13; pop %r12; pop %rbp; pop %rbx
    ret
.globl thread_entry
thread_entry:
    call thread_start
    ud2

// Application processors start here in real mode, copied to a page below 1 MiB.
// The page ends with: +0xfe0 cr3, +0xfe8 stack, +0xff0 entry point.
.globl ap_start, ap_end
.balign 16
ap_start:
.code16
    cli
    mov %cs, %ax
    mov %ax, %ds
    xor %ebx, %ebx
    mov %ax, %bx
    shl $4, %ebx                       // linear address of this page
    lea (ap_gdt - ap_start)(%ebx), %eax
    mov %eax, (ap_gdtr - ap_start + 2)
    lgdtl (ap_gdtr - ap_start)
    mov %cr4, %eax
    or $0x20, %eax                     // PAE
    mov %eax, %cr4
    mov (0xfe0), %eax
    mov %eax, %cr3
    mov $0xc0000080, %ecx
    rdmsr
    or $0x900, %eax                    // LME, NXE
    wrmsr
    mov %cr0, %eax
    and $0x9fffffff, %eax              // caches on
    or $0x80010001, %eax               // PG, WP, PE
    mov %eax, %cr0
    lea (ap_long - ap_start)(%ebx), %eax
    mov %eax, (ap_jmp - ap_start)
    ljmpl *(ap_jmp - ap_start)
.balign 8
ap_gdt: .quad 0, 0x00af9b000000ffff, 0x00cf93000000ffff
ap_gdtr: .word 23
    .long 0
ap_jmp: .long 0
    .word 8
.code64
ap_long:
    mov $0x10, %eax
    mov %eax, %ds
    mov %eax, %es
    mov %eax, %ss
    mov 0xfe8(%rbx), %rsp
    mov 0xff0(%rbx), %rax
    xor %ebp, %ebp
    call *%rax
ap_end:

.macro PUSH_REGS
    push %rax; push %rbx; push %rcx; push %rdx; push %rsi; push %rdi; push %rbp
    push %r8; push %r9; push %r10; push %r11; push %r12; push %r13; push %r14; push %r15
.endm
.macro POP_REGS
    pop %r15; pop %r14; pop %r13; pop %r12; pop %r11; pop %r10; pop %r9; pop %r8
    pop %rbp; pop %rdi; pop %rsi; pop %rdx; pop %rcx; pop %rbx; pop %rax
.endm

isr_common:
    testb $3, 24(%rsp)        // from user mode?
    jz 1f
    swapgs
1:  PUSH_REGS
    cld
    mov %rsp, %rdi
    call intr_dispatch
.globl regs_return
regs_return:                  // expects %rsp to point at a struct regs
    cli
    POP_REGS
    add $16, %rsp
    testb $3, 8(%rsp)
    jz 1f
    swapgs
1:  iretq

.globl syscall_entry
syscall_entry:                // struct regs is built by hand: vec = 256, err = original rax for restarts
    swapgs
    mov %rsp, %gs:16
    mov %gs:24, %rsp
    push $0x23
    push %gs:16
    push %r11
    push $0x2b
    push %rcx
    push %rax
    push $256
    PUSH_REGS
    mov %rsp, %rdi
    call syscall_dispatch
    test %al, %al
    jz regs_return
    POP_REGS                  // fast path: sysret, only when rip/rflags are unchanged
    mov 40(%rsp), %rsp
    swapgs
    sysretq

.altmacro
.macro STUB n
    .balign 16
    .if (\n == 8) || (\n >= 10 && \n <= 14) || (\n == 17) || (\n == 21) || (\n == 29) || (\n == 30)
    .else
    push $0
    .endif
    push $\n
    jmp isr_common
.endm
.balign 16
.globl isr_stubs
isr_stubs:
.set i, 0
.rept 256
    STUB %i
    .set i, i+1
.endr

.bss
.balign 16
.skip 32768
boot_stack_top:
