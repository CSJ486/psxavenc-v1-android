ENTRY(_start)

SECTIONS {
  . = 0x80010000;

  .text : {
    *(.text.startup*)
    *(.text*)
    *(.rodata*)
    . = ALIGN(4);
  }

  .data : {
    *(.data*)
    *(.sdata*)
    . = ALIGN(4);
  }

  __bss_start = .;
  .bss : {
    *(.bss*)
    *(.sbss*)
    *(COMMON)
    . = ALIGN(4);
  }
  __bss_end = .;

  /DISCARD/ : {
    *(.reginfo)
    *(.MIPS.abiflags)
    *(.pdr)
    *(.gnu.attributes)
    *(.comment)
    *(.note*)
  }
}
