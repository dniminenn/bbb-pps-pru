/* SPDX-License-Identifier: MIT-0 */
/* Loaded by U-Boot at LOAD_ADDR (from the Makefile) and entered at its first
 * byte, the vector table (vectors.S), which carries the boot hook's magic. */
ENTRY(_start)

SECTIONS
{
  . = LOAD_ADDR;
  .text :
  {
    KEEP(*(.text.vectors))
    KEEP(*(.text.start))
    *(.text .text.*)
  }
  .rodata : { *(.rodata .rodata.*) }
  .data : { *(.data .data.*) }
  . = ALIGN(64);
  .bss (NOLOAD) :
  {
    _bss_start = .;
    *(.bss .bss.* COMMON)
    . = ALIGN(4);
    _bss_end = .;
  }
  . = ALIGN(16);
  . += 0x1000;
  _fault_stack_top = .;
  . += 0x10000;
  _stack_top = .;
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) }
}
