#!/bin/sh
# SuperFW Music v0.7.7 构建：播放器 + TXT 阅读器合并版
set -e
T="${ARM_PREFIX:-arm-none-eabi-}"
CF="-D__GBA__ -DSUPERCHIS_IO -mcpu=arm7tdmi -marm -Os -fno-ipa-cp -fno-ipa-cp-clone -fno-builtin -ffunction-sections -fdata-sections -I. -I../src -I../fatfs -I../reader/src"
# 阅读器代码 XIP 在 ROM 0x08160000，与 EWRAM 播放器代码距离超过 BL 范围，
# 必须 -mlong-calls；Thumb 与独立版一致。
RF="-D__GBA__ -DSUPERCHIS_IO -DSTANDALONE_READER -mcpu=arm7tdmi -mthumb -Os -mlong-calls -fno-builtin -ffunction-sections -fdata-sections -I../reader/src -I.. -I../src -I../fatfs"
# ROM 固定布局（与 main_wav_v058.c 的 font_base_addr 一致）：
#   0x040000 font12.bin / 0x060000 fonts-ext.pack / 其后 GBK 表 / GB2312 表
#   0x160000 阅读器代码 / 补齐到 0x180000（1.5MB）
set -- $(python3 - <<'PY'
import os
font = 0x60000
gbk = (font + os.path.getsize('../reader/res/fonts-ext.pack') + 3) & ~3
gb2312 = (gbk + os.path.getsize('../reader/res/cheat_gbk.bin') + 3) & ~3
end = gb2312 + os.path.getsize('../reader/res/gb2312_tbl.bin')
assert end < 0x160000, hex(end)
print("0x%08x 0x%08x" % (0x08000000 + gbk, 0x08000000 + gb2312))
PY
)
GBK_ADDR=$1; GB2312_ADDR=$2
echo "GBK=$GBK_ADDR GB2312=$GB2312_ADDR"

${T}gcc -D__GBA__ -DSUPERCHIS_IO -mcpu=arm7tdmi -marm -Os -g -fno-builtin -ffunction-sections -fdata-sections -I. -I../src -I../fatfs -I../reader/src -c main_wav_v058.c -o main_wav_v058.o
${T}gcc $CF -DSC_FAST_ROM_MIRROR="use_fast_mirror()" -DSD_PREERASE_BLOCKS_WRITE -c ../src/supercard_driver.c -o scdrv.o
${T}gcc $CF -c ../fatfs/ff.c -o ff.o
${T}gcc $CF -c ../fatfs/diskio.c -o diskio.o
${T}gcc $CF -c ../fatfs/ffsystem.c -o ffsystem.o
${T}gcc $CF -c ../fatfs/ffunicode.c -o ffunicode.o
${T}gcc $CF -c audio_sw_v058.S -o audio_sw_v058.o
# 阅读器对象（文件名 reader_*.o 供链接脚本匹配）
${T}gcc $RF -c ../reader/src/reader.c -o reader_reader.o
${T}gcc $RF -DNO_SUPERCARD_INIT -c ../reader/src/fonts/font_render.c -o reader_font.o
${T}gcc $RF -c ../reader/src/utf_util.c -o reader_utf.o
${T}gcc $RF -c ../reader/src/nanoprintf.c -o reader_npf.o
${T}gcc $RF -c ../reader/src/gbahw.c -o reader_gbahw.o
${T}gcc -mcpu=arm7tdmi -DGBK_ROM_ADDR=$GBK_ADDR -DGB2312_ROM_ADDR=$GB2312_ADDR -c ../reader/src/rom_assets.S -o reader_assets.o
${T}gcc -mcpu=arm7tdmi -nostartfiles -Wl,--gc-sections -Wl,--no-check-sections -T app_mirror.ld app_crt0.o main_wav_v058.o scdrv.o ../src/supercard_io.o ../src/crc.o ff.o diskio.o ffsystem.o ffunicode.o audio_sw_v058.o reader_reader.o reader_font.o reader_utf.o reader_npf.o reader_gbahw.o reader_assets.o -o app_v077.elf
# EWRAM 载荷与阅读器 ROM 代码分开导出
${T}objcopy -O binary -j .text -j .iwram_hot -j .rodata -j .data app_v077.elf app_v077.bin
${T}objcopy -O binary -j .reader_rom app_v077.elf reader_rom.bin
python3 -c "d=open('app_v077.bin','rb').read(); d+=b'\0'*((-len(d))%4); open('app_v077.bin','wb').write(d); print('payload',len(d))"
cp -f app_v077.bin app.bin
${T}gcc -mcpu=arm7tdmi -c boot_use.S -o boot.o
${T}gcc -mcpu=arm7tdmi -nostartfiles -T rom.ld boot.o -o sMusic_v077.elf
${T}objcopy -O binary sMusic_v077.elf sMusic_v077.gba
python3 - <<'PY'
import os
rom = open('sMusic_v077.gba','rb').read()
assert len(rom) < 0x40000, len(rom)
d = bytearray(rom)
def pad_to(off, fill=0xFF):
    assert len(d) <= off, (hex(len(d)), hex(off))
    d.extend(bytes([fill]) * (off - len(d)))
pad_to(0x40000); d += open('assets/font12.bin','rb').read()
pad_to(0x60000); d += open('../reader/res/fonts-ext.pack','rb').read()
pad_to((len(d)+3) & ~3, 0); d += open('../reader/res/cheat_gbk.bin','rb').read()
pad_to((len(d)+3) & ~3, 0); d += open('../reader/res/gb2312_tbl.bin','rb').read()
pad_to(0x160000); d += open('reader_rom.bin','rb').read()
print('reader code', os.path.getsize('reader_rom.bin'), 'rom end', hex(len(d)))
assert len(d) <= 0x180000
pad_to(0x180000)
open('sMusic_v077.gba','wb').write(d)
print('rom', len(d), 'bytes')
PY
python3 fixhdr.py sMusic_v077.gba
${T}size app_v077.elf
${T}objdump -h app_v077.elf | grep -E "reader_rom|reader_bss|\.bss|\.text|\.data"
python3 - <<'PY'
import subprocess, os
T = os.environ.get('ARM_PREFIX', 'arm-none-eabi-')
out = subprocess.check_output([T+'objdump','-h','app_v077.elf'], text=True)
for line in out.splitlines():
    parts = line.split()
    if len(parts) > 2 and parts[1] == '.reader_bss':
        size = int(parts[2], 16)
        print('reader_bss', size, 'cover_storage 28800')
        assert size <= 28800, size
PY
