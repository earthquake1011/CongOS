ENTRY(_start)
SECTIONS {
    . = 0xffffffff80000000;
    .text : { *(.text.boot) *(.text .text.*) }
    . = ALIGN(4096);
    .rodata : { *(.rodata .rodata.*) }
    . = ALIGN(4096);
    .data : { *(.data .data.*) }
    .bss : { *(.bss .bss.*) *(COMMON) }
    _end = .;
    /DISCARD/ : { *(.eh_frame*) *(.comment) *(.note*) }
}
