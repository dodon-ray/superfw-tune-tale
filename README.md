# SuperFW Music

在 GBA / GBA SP 上边听歌边看小说的音乐播放器 + TXT 阅读器，以及配套的离线转码工具。
运行于 SuperCard SD / SuperChis 烧录卡，由 SuperFW 固件引导启动。

![音乐库](screenshots/player-library.png)
![封面页](screenshots/player-cover.png)
![CD 页](screenshots/player-cd.png)
![书架](screenshots/reader-bookshelf.png)
![阅读](screenshots/reader-reading.png)
![转码工具](screenshots/converter.png)

## 功能

播放器（v0.7.7，`player/`）：

- 播放 SD 卡 `MUSIC/` 目录下的 WAV（32768 Hz 单声道为推荐规格，8/16-bit 均可），
  Direct Sound DMA 输出；「高保真」模式在 16 位域做增益 + 一阶噪声整形。
- 曲库最多 256 首，支持 `MUSIC/` 下一层子文件夹（按专辑分文件夹），左右键整页翻页。
- 中文歌名：`MUSIC/TITLES.TXT` 映射 8.3 短名到原歌名，列表与播放页显示中文名。
- 现代 / 复古两套主题，封面、歌词（LRC）、CD 旋转、频谱四种播放视图；
  顺序播放 / 单曲循环、三档音量、熄屏听歌。
- 内置 TXT 小说阅读器：全卡书架浏览，UTF-8 / GBK / UTF-16 LE / BE 自动识别，
  书签、续读、字号、配色、护眼、全屏阅读；阅读中音乐持续播放，
  可暂停 / 切下一首，底栏显示当前歌曲。书签与续读数据与 SuperFW 固件阅读器互认。
- 任意界面先按住 L+R 再按 START 弹快捷菜单，可返回 SuperFW 固件页、重启播放器
  或继续使用；阅读菜单最后一项也可直接返回固件页。

转码工具（v1.2，`converter/`）：

- 单文件离线 HTML，浏览器打开即用，不联网、不上传。
- MP3 / FLAC / WAV / OGG / M4A / AAC / AIFF 转 32768 Hz 单声道 WAV；
  封面（外置图或 MP3/FLAC 内嵌封面）转 120×120 BGR555 RAW；LRC 歌词同名配对透传。
- 自动改 8.3 文件名并生成 `TITLES.TXT` 中文歌名映射，打包成可直接拷卡的 `Music/` 压缩包。

## 使用

1. 用转码工具把歌曲转好，把生成的 `Music/` 文件夹放到 SD 卡根目录；
   小说 `.txt` 放任意文件夹（如 `NOVELS/`）。
2. 把播放器 ROM（`sMusic_v077.gba`，自行编译或从 Release 下载）拷到 SD 卡，
   用 SuperFW 固件启动。第一次若提示生成补丁，选「否」即可。
3. 键位见 [docs/keys.md](docs/keys.md)，卡内目录与文件格式见
   [docs/sd-card-format.md](docs/sd-card-format.md)，完整使用说明见
   [docs/usage.md](docs/usage.md)。

转码流程：打开 `converter/SuperFW-Music-Converter.html`（或双击
`converter/启动转码工具.bat`），把歌曲、封面、`.lrc` 歌词一起拖进去，
确认队列配对后点「开始转码」，下载的压缩包解压后把 `Music/` 放到 SD 卡根目录。

## 自己编译播放器

需要 ARM 裸机工具链与 Python 3。推荐 xPack `arm-none-eabi-gcc 13.2.1 (20231009)`
（https://xpack.github.io/dev-tools/arm-none-eabi-gcc/ ），
其它版本的 arm-none-eabi-gcc 大多也能构建，但产物哈希可能不同。

```sh
cd player/mp3app
# 工具链在 PATH 里时：
sh build_v077.sh
# 或指定前缀：
ARM_PREFIX=/path/to/arm-none-eabi- sh build_v077.sh
sha256sum sMusic_v077.gba
```

产物 `sMusic_v077.gba` 固定 1572864 字节（1.5 MiB）。
v0.7.7 发布固件 SHA256：
`254e1d1e003c7dfc964ffdf62be40971516569c78e6cfc2883150e7db8723d86`。
内存布局与合并方式见 [player/README_BUILD.md](player/README_BUILD.md)。

转码工具无需构建，`converter/` 里的 HTML 直接用浏览器打开。

## 仓库结构

```
player/      播放器 + 阅读器源码与构建脚本
converter/   转码工具（单文件 HTML + Windows 启动脚本）
docs/        使用说明、键位表、卡内文件格式
screenshots/ 截图
```

## 致谢与授权

本项目整体以 GPL-3.0 发布（见 [LICENSE](LICENSE)）。底座来自
David Guillen Fandos 的 SuperFW 开源固件（GPL-3.0-or-later）；
FAT 文件系统为 ChaN 的 FatFs；阅读器与 SuperFW Prism 固件内置阅读器同源；
nanoprintf 为 0BSD/Unlicense 双许可。各组件出处、许可证与二进制资源说明
（包括字库包出处未确认的风险提示）见 [THIRD_PARTY.md](THIRD_PARTY.md)。
版本简史见 [CHANGELOG.md](CHANGELOG.md)。
