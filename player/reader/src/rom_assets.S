@ Absolute symbols pointing at read-only tables appended after the shell code
@ in the ROM image (see build.sh). Addresses come from the build flags.
    .section .text
    .arm
    .global gb2312_tbl
    .set gb2312_tbl, GB2312_ROM_ADDR
    .global txt_gbk_tbl
    .set txt_gbk_tbl, GBK_ROM_ADDR
