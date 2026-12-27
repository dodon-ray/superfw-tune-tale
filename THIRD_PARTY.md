# 第三方组件与授权说明

本仓库整体以 GPL-3.0 发布（见 LICENSE）。各组成部分出处如下，
源码文件头原有版权声明均原样保留。

| 组件 | 位置 | 出处 / 作者 | 许可证 |
|---|---|---|---|
| SuperFW 固件底座（SuperCard 驱动、CRC、硬件 IO 等） | `player/src/` | David Guillen Fandos（davidgfnet/superfw） | GPL-3.0-or-later（见各文件头） |
| FatFs R0.15 w/patch1 | `player/fatfs/` | ChaN | 自由许可：再分发须保留版权声明与免责声明（见 ff.c 文件头） |
| TXT 阅读器 | `player/reader/src/reader.c` 等 | 与 SuperFW Prism 固件内置阅读器同源，随固件 GPL 系发布 | GPL-3.0（随本仓库） |
| nanoprintf | `player/reader/src/nanoprintf.*` | Charles Nicholson | 0BSD / Unlicense 双许可（见文件头与文件尾） |
| 播放器主程序、阅读器合并胶水、转码工具 | `player/mp3app/`、`converter/` | SuperFW Music 项目 | GPL-3.0 |

## 二进制资源（重要提示）

以下文件为二进制资源，随仓库分发，使用者请自行确认其授权状态：

- `player/reader/res/fonts-ext.pack`（约 984 KB 阅读器字库包）：
  **出处未确认**。它来自 Prism 固件阅读器的拆出版，原始字体来源与授权不明。
  如需商用或再分发，请先自行核实；介意者可替换为自有授权字库后重新构建。
- `player/reader/res/cheat_gbk.bin`、`player/reader/res/gb2312_tbl.bin`：
  GBK / GB2312 码表，同样来自固件拆出版，出处未单独确认。
- `player/mp3app/assets/font12.bin`：播放器 12px 字体，随播放器底座而来。
- `player/mp3app/header.bin`：GBA ROM 头模板。
- 预编译对象 `player/mp3app/app_crt0.o`、`player/src/crc.o`、
  `player/src/supercard_io.o`：构建必需件，对应源码在仓库内
  （`crt0.S`、`crc.c`、`supercard_io.S`），保留预编译件是为了与发布固件逐字节一致。
