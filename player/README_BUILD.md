# SuperFW Music v0.7.7 源码构建说明（播放器 + TXT 阅读器合并版）

本目录为仓库的 `player/`。授权见仓库根目录 LICENSE 与 THIRD_PARTY.md。

```
player/
  mp3app/   播放器主程序（main_wav_v058.c，含阅读器模式胶水）、IRQ 汇编、
            启动代码、链接脚本、构建脚本 build_v077.sh、字体、ROM 头
  src/      SuperCard 驱动、硬件 IO、CRC（crc.o / supercard_io.o 为必需预编译件）
  fatfs/    FatFs（播放器与阅读器共用同一份，含逐扇区屏蔽采样中断的 diskio）
  reader/   TXT 阅读器（Prism 固件 reader.c 拆出版 v1.0 同源）
    src/    reader.c、字库渲染、UTF/GBK 工具、nanoprintf、硬件封装
    res/    字库包 fonts-ext.pack、GBK 表、GB2312 表（与阅读器 v1.0 字节一致）
```

## 构建

```sh
cd player/mp3app
ARM_PREFIX=/path/to/arm-none-eabi- sh build_v077.sh
sha256sum mp3app/sMusic_v077.gba
```

- 工具链 xPack `arm-none-eabi-gcc 13.2.1 (20231009)`，Python 3。
- 产物 `sMusic_v077.gba`，固定 1572864 字节（1.5MiB）。

## 合并方式（内存布局）

EWRAM（251KiB）几乎被播放器占满，所以阅读器这样放：

- **阅读器代码在 ROM 里直接执行（XIP）**：ROM 0x160000 起，Thumb + `-mlong-calls`，
  不占 EWRAM。ROM 布局：0x40000 播放器 font12、0x60000 阅读器字库包、
  其后 GBK/GB2312 表、0x160000 阅读器代码，补齐 1.5MiB。全部在 16MiB 内，
  不与 SuperChis 的 SD 接口映射（0x09xxxxxx）冲突。
- **阅读器 bss（约 19.1KiB）叠在播放器封面缓冲（28.8KiB）上分时复用**：
  阅读时不用封面，回播放器时封面重新加载；阅读状态（书/页）退出前导出保存。
  链接脚本 `.reader_bss` 段地址 = `cover_storage`，构建脚本断言不超 28800。
- 为腾 EWRAM：主程序改 `-Os`（原 `-O2`）、歌词缓冲 8192→5120、
  toast 宽 96→72、读文件缓冲 2048→1024。CD 旋转/音频回归已验证不退步。
- 阅读器界面只在画面变化时重绘（ROM 执行全屏重绘较慢，逐帧重绘会拖垮
  音频补给出现重复段）；提示计时按真实帧数递减。

## 音频连续性设计

- Timer1 中断换 bank 不变；阅读/列表/设置主循环每帧调用音频服务补 bank，
  曲终按播放模式自动下一首/单曲循环。
- 翻页排版、跳 10%、切编码、书签写卡等重操作前先把缓冲补满
  （约 2 秒 PCM），操作期间靠缓冲 + 中断换块。
- diskio 逐扇区屏蔽采样中断（播放器原有），阅读器读写卡同样受益。
- 阅读模式内 SD 写走慢镜像（slowsd，与固件一致），读路径不受影响。

## 兼容

- 播放器：MUSIC/、TITLES.TXT、MUSIC.CFG 格式不变；256 首/子文件夹不变。
- 阅读器：`/.superfw/` 下 reader.cfg / reader-enc.txt / bookmark.txt /
  lastpos.txt 与固件阅读器、独立版 v1.0 互认。
- 驱动用播放器现有驱动（SD + Chis）；阅读器字库/码表在 ROM 低 16MiB，
  与 SD 映射不冲突。
