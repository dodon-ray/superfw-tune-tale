OUTPUT_FORMAT("elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(_start)
MEMORY { ROM : ORIGIN = 0x08000000, LENGTH = 2048K }
SECTIONS {
  .text : ALIGN(4) { *(.text*) } > ROM
}
