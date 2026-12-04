ENTRY(_vectors)
SECTIONS
{
    . = 0x84000000;
    .text : {
        KEEP(*(.vectors))
        *(.text .text.*)
    }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    .bss (NOLOAD) : ALIGN(8) {
        __bss_start = .;
        *(.bss .bss.* COMMON)
        __bss_end = .;
        . = ALIGN(8);
        . += 0x1000;
        __stack_top = .;
    }
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) }
}
