OUTPUT_FORMAT("elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(entrypoint)

MEMORY {
  EWRAM : ORIGIN = 0x027C0000, LENGTH = 251K
  /* IWRAM 低 16 KiB：热代码区。Timer1 IRQ 处理程序拷在 0x03004000，
     栈在 0x03006000 以上，都不与这里重叠。 */
  IWRAM : ORIGIN = 0x03000000, LENGTH = 16K
  /* v0.7.0：阅读器代码直接在 ROM 里执行（XIP），不占 EWRAM。
     ROM 布局见 build_v070.sh：0x160000 起放阅读器代码。 */
  READER_ROM : ORIGIN = 0x08160000, LENGTH = 64K
}

SECTIONS {
  /* 阅读器代码/只读数据先于通用 .text/.rodata 匹配，落到 ROM 区。 */
  .reader_rom : ALIGN(4) {
    *reader_*.o(.text* .rodata* .glue_7 .glue_7t)
    . = ALIGN(4);
  } > READER_ROM

  .text : ALIGN(4) {
    KEEP(*(.text.entrypoint))
    *(.text*)
    *(.glue_7) *(.glue_7t)
  } > EWRAM

  .iwram_hot : ALIGN(4) {
    __iwram_hot_start = .;
    *(.iwram_hot)
    *(.iwram.text)
    *(.iwram_code)
    . = ALIGN(4);
    __iwram_hot_end = .;
  } > IWRAM AT > EWRAM
  __iwram_hot_lma = LOADADDR(.iwram_hot);

  .rodata : ALIGN(4) {
    *(.rodata*)
  } > EWRAM

  .data : ALIGN(4) {
    *(.data*)
  } > EWRAM

  .bss (NOLOAD) : ALIGN(4) {
    __bss_start__ = .;
    *(.bss*)
    *(COMMON)
    . = ALIGN(4);
    __bss_end__ = .;
  } > EWRAM

  /* v0.7.0：阅读器 bss/data 叠在播放器封面缓冲上分时复用。
     阅读时不用封面；回播放器时封面重新加载，阅读状态已导出保存。
     .data 初值不保留：阅读器 data 只有 rd_gbk 指针，rd_gbk_pick()
     每次进阅读都会重新赋值。构建脚本断言本段 <= 28800。 */
  .reader_bss cover_storage (NOLOAD) : ALIGN(4) {
    *reader_*.o(.data*)
    *reader_*.o(.bss* .sbss*)
    *reader_*.o(COMMON)
    . = ALIGN(4);
  }
}
