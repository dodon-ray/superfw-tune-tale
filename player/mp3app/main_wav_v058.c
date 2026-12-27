#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "ff.h"
#include "supercard_driver.h"
#include "font8.h"
#include "reader.h"   /* v0.7.0 阅读器接口（reader/src） */

typedef uint8_t u8;
typedef int16_t s16;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;

#define REG_DISPCNT   (*(volatile u16*)0x04000000)
#define REG_VCOUNT    (*(volatile u16*)0x04000006)
#define REG_BGPD      (*(volatile u16*)0x05000000)
#define REG_KEYINPUT  (*(volatile u16*)0x04000130)
#define REG_WAITCNT   (*(volatile u16*)0x04000204)
#define REG_IE        (*(volatile u16*)0x04000200)
#define REG_IF        (*(volatile u16*)0x04000202)
#define REG_IME       (*(volatile u16*)0x04000208)
#define REG_TM0CNT_L  (*(volatile u16*)0x04000100)
#define REG_TM0CNT_H  (*(volatile u16*)0x04000102)
#define REG_TM1CNT_L  (*(volatile u16*)0x04000104)
#define REG_TM1CNT_H  (*(volatile u16*)0x04000106)
#define VRAM          ((volatile u16*)0x06000000)
/* Bitmap mode 3 leaves the last 16 KiB of VRAM to objects.  The CD label is
   one 64x64 8bpp affine object, so the CPU never redraws the disc pixels. */
#define OBJ_VRAM      ((volatile u16*)0x06014000)
#define OBJ_PAL       ((volatile u16*)0x05000200)
#define OAM           ((volatile u16*)0x07000000)
#define OAM_AFF_PA    (*(volatile s16*)0x07000006)
#define OAM_AFF_PB    (*(volatile s16*)0x0700000E)
#define OAM_AFF_PC    (*(volatile s16*)0x07000016)
#define OAM_AFF_PD    (*(volatile s16*)0x0700001E)
#define REG_SOUNDCNT_L (*(volatile u16*)0x04000080)
#define REG_SOUNDCNT_H (*(volatile u16*)0x04000082)
#define REG_SOUNDCNT_X (*(volatile u16*)0x04000084)
#define REG_DMA1SAD   (*(volatile u32*)0x040000BC)
#define REG_DMA1DAD   (*(volatile u32*)0x040000C0)
#define REG_DMA1CNT_L (*(volatile u16*)0x040000C4)
#define REG_DMA1CNT_H (*(volatile u16*)0x040000C6)
#define REG_DMA3SAD   (*(volatile u32*)0x040000D4)
#define REG_DMA3DAD   (*(volatile u32*)0x040000D8)
#define REG_DMA3CNT   (*(volatile u32*)0x040000DC)

#define KEY_A      0x0001
#define KEY_B      0x0002
#define KEY_SELECT 0x0004
#define KEY_START  0x0008
#define KEY_RIGHT  0x0010
#define KEY_LEFT   0x0020
#define KEY_UP     0x0040
#define KEY_DOWN   0x0080
#define KEY_R      0x0100
#define KEY_L      0x0200

/* One binary carries both skins.  All drawing code reads this palette, so a
   settings switch can repaint the whole UI without a reboot. */
static u8 ui_theme = 0;
static u8 list_rows = 9;
/* Vertical draw clip.  While it is narrower than the screen the painting
   helpers drop pixels outside it, which is what makes a partial repaint
   possible without clearing (and flashing) the whole page. */
static s16 g_clip_y0 = 0;
static s16 g_clip_y1 = 159;

/* Corner badge (R+A playback-mode hint): the pixels it covers are saved here
   so it can be removed without repainting the whole page. */
#define TOAST_H 16
#define TOAST_MAXW 72 /* 实际最长 RESUME mm:ss 约70px，96足够（v0.6.24 省1KiB给曲库） */
static u16 toast_save[TOAST_H * TOAST_MAXW];
static s16 toast_x = -1;
static u16 toast_w = 0;
static u16 pal_bg, pal_fg, pal_dim, pal_acc, pal_acc2, pal_sel, pal_panel;
static u16 pal_red, pal_cyan, pal_yel, pal_body, pal_body_hi, pal_body_lo;
static u16 pal_edge, pal_lcd_bg, pal_lcd, pal_lcd_dim;
#define C_BG      pal_bg
#define C_FG      pal_fg
#define C_DIM     pal_dim
#define C_ACC     pal_acc
#define C_ACC2    pal_acc2
#define C_SEL     pal_sel
#define C_PANEL   pal_panel
#define C_RED     pal_red
#define C_CYAN    pal_cyan
#define C_YEL     pal_yel
#define C_BODY    pal_body
#define C_BODY_HI pal_body_hi
#define C_BODY_LO pal_body_lo
#define C_EDGE    pal_edge
#define C_LCD_BG  pal_lcd_bg
#define C_LCD     pal_lcd
#define C_LCD_DIM pal_lcd_dim

static void apply_theme(int theme) {
  ui_theme = theme ? 1 : 0;
  list_rows = ui_theme ? 8 : 9;
  if (!ui_theme) {
    C_BG=0x1082; C_FG=0x7FFF; C_DIM=0x5ACB; C_ACC=0x03E0; C_ACC2=0x021F;
    C_SEL=0x3186; C_PANEL=0x18C3; C_RED=0x001F; C_CYAN=0x7FE0; C_YEL=0x03FF;
    C_BODY=0x5AD6; C_BODY_HI=0x6B5A; C_BODY_LO=0x4210; C_EDGE=0x318C;
    C_LCD_BG=0x0100; C_LCD=0x07E0; C_LCD_DIM=0x0320;
  } else {
    C_BG=0x0000; C_FG=0x7FFF; C_DIM=0x5294; C_ACC=0x7FE0; C_ACC2=0x7C1F;
    C_SEL=0x2104; C_PANEL=0x10A2; C_RED=0x001F; C_CYAN=0x7FE0; C_YEL=0x03FF;
    C_BODY=0x18E3; C_BODY_HI=0x4228; C_BODY_LO=0x0841; C_EDGE=0x2945;
    C_LCD_BG=0x0841; C_LCD=0x07FF; C_LCD_DIM=0x0320;
  }
}

#define PCM_BLOCK 16384
#define IRQ_TIMER1 0x0010
#define COVER_W 120
#define COVER_H 120
#define VIEW_COVER 0
#define VIEW_LYRICS 1
#define VIEW_CD 2
#define VIEW_SPEC 3
#define VIEW_COUNT 4

#define FONT12_BASE ((const u8*)0x08040000)

bool isgba = true;
bool slowsd = false;

static FATFS fs;
static DIR dir;
static FILINFO fno;
static t_card_info card;

#define MUSIC_DIR "Music"
/* v0.6.24 曲库扩容：256 首 + MUSIC/ 下一层子文件夹（最多 31 个）。
   条目紧凑存储：文件名/文件夹名进 4 KiB 字符串池（8.3 短名 256 首约
   3.3 KiB，长文件名按池容量收，装不下退回 8.3 别名），条目只存池偏移、
   目录索引和 TITLES.TXT 里标题文本的文件偏移（标题按需读，不占池）。 */
#define MAX_SONGS 256
#define MAX_DIRS 32
#define STR_POOL_SIZE 4096
typedef struct {
  u16 name_off;   /* str_pool 偏移：文件名（含扩展名） */
  u16 title_off;  /* TITLES.TXT 标题偏移 +1，0 = 无映射 */
  u8 dir;         /* 0 = MUSIC/ 根，其余为子文件夹索引 */
  u8 pad;
} SongEntry;
static SongEntry songs[MAX_SONGS];
static u16 dir_name_off[MAX_DIRS];
static char str_pool[STR_POOL_SIZE];
static u16 str_pool_used;
static int ncount;
static int ndirs;   /* 含根目录 0 */

static u16 pool_add(const char *str) {
  int n = (int)strlen(str) + 1;
  if (str_pool_used + n > STR_POOL_SIZE) return 0xFFFF;
  u16 off = str_pool_used;
  memcpy(str_pool + off, str, n);
  str_pool_used = (u16)(str_pool_used + n);
  return off;
}
static const char *song_file_name(int idx) { return str_pool + songs[idx].name_off; }
static const char *dir_name(int d) { return d ? str_pool + dir_name_off[d] : ""; }
static void make_song_path(char *out, int idx) {
  strcpy(out, MUSIC_DIR "/");
  if (songs[idx].dir) {
    strcat(out, dir_name(songs[idx].dir));
    strcat(out, "/");
  }
  strcat(out, song_file_name(idx));
}
/* 标题缓存：列表可见行（最多 9 行）+ 局部重画邻行，足够覆盖一屏。 */
#define TITLE_CACHE_N 10
#define TITLE_CACHE_LEN 48
static int title_cache_idx[TITLE_CACHE_N];
static char title_cache[TITLE_CACHE_N][TITLE_CACHE_LEN];
static void title_cache_clear(void) {
  for (int i = 0; i < TITLE_CACHE_N; i++) title_cache_idx[i] = -1;
}
/* 从 TITLES.TXT 按偏移读标题到 out（截断到 cap-1 且不切断 UTF-8）。
   返回 1 = 读到非空标题。文件缺失/偏移失效返回 0，调用方回退文件名。 */
static int read_title_at(u16 off_plus1, char *out, int cap) {
  if (!off_plus1) return 0;
  FIL f;
  if (f_open(&f, MUSIC_DIR "/TITLES.TXT", FA_READ) != FR_OK) return 0;
  UINT br = 0;
  int ok = 0;
  if (f_lseek(&f, off_plus1 - 1) == FR_OK &&
      f_read(&f, out, cap - 1, &br) == FR_OK && br) {
    out[br] = 0;
    int n = 0;
    while (out[n] && out[n] != '\n' && out[n] != '\r') n++;
    while (n > 0 && (out[n-1] == ' ' || out[n-1] == '\t')) n--;
    /* 截断点落在 UTF-8 续字节上时回退到完整字符 */
    if (n == cap - 1) {
      /* v0.7.2：截断点在汉字中间时回退到完整字符边界。旧判断查 out[n]
         （恒为 NUL）永远不成立，残缺序列会被解码器当续字节继续读。 */
      while (n > 0 && ((u8)out[n-1] & 0xC0) == 0x80) n--;
      if (n > 0 && (u8)out[n-1] >= 0xC0) n--;
    }
    out[n] = 0;
    ok = n > 0;
  }
  f_close(&f);
  return ok;
}
static void song_base_name(int idx, char *out, int cap) {
  const char *name = song_file_name(idx);
  int n = 0;
  while (name[n] && name[n] != '.' && n < cap - 1) { out[n] = name[n]; n++; }
  out[n] = 0;
}
/* 列表行显示名：有映射用中文标题，否则文件名（含扩展名，与旧版一致）。 */
static const char *row_display_name(int idx) {
  for (int i = 0; i < TITLE_CACHE_N; i++)
    if (title_cache_idx[i] == idx) return title_cache[i];
  int slot = 0;
  for (int i = 0; i < TITLE_CACHE_N; i++)
    if (title_cache_idx[i] < 0) { slot = i; break; }
  if (!read_title_at(songs[idx].title_off, title_cache[slot], TITLE_CACHE_LEN)) {
    const char *name = song_file_name(idx);
    int n = (int)strlen(name);
    if (n > TITLE_CACHE_LEN - 1) {
      n = TITLE_CACHE_LEN - 1;
      while (n > 0 && ((u8)name[n-1] & 0xC0) == 0x80) n--;
      if (n > 0 && (u8)name[n-1] >= 0xC0) n--;
    }
    memcpy(title_cache[slot], name, n);
    title_cache[slot][n] = 0;
  }
  title_cache_idx[slot] = idx;
  return title_cache[slot];
}
static int sel, top;
static int play_idx = -1;   /* v0.7.0：正在放的歌（sel 是列表光标，可不同） */
static char status[64];
static u8 opt_hints = 1;
static u8 opt_lyrics = 1;
static u8 opt_art = 1;
/* 0 = 顺序播放（一首播完自动下一首，最后一首播完停止）
   1 = 单曲循环（一首播完从头再来）
   R + A 可在播放中直接切换，设置页里也能改。 */
static u8 opt_loop = 0;
/* 音量：0 标准 1 加大 2 最大。
   GBA 的 DAC 与功放已经拧到最大（SOUNDCNT_L = 7/7，SOUNDCNT_H 直通 A 通道 100%），
   所以再想更响只能在数字域做响度曲线（见 build_gain_lut，v0.7.3 重调）。 */
static u8 vol_level = 0;
static u8 gain_lut[256];
static s16 gain_tab[4096];
/* 8 位单声道高保真专用表：hifi8_tab[p] = gain16((p-128)<<8)，随音量档重建。
   省掉每样本的移位/夹取/索引计算，输出与原公式逐字节一致。 */
static s16 hifi8_tab[256];
/* 热代码放 IWRAM（0x03000000，IRQ 处理程序在 0x03004000 之下互不重叠）：
   程序本体在 EWRAM，指令取指带等待周期，CD 旋转/音频填充这类每帧热循环
   搬到 IWRAM 后取指零等待。启动时由 main() 从 EWRAM 载入地址拷贝过去。 */
#define HOT_IWRAM __attribute__((section(".iwram_hot"), noinline, noclone))
static u8 gain_lut_level = 0xFF;
/* 音质开关。GBA 的 Direct Sound 只有 8 位 DAC（FIFO 每次出队 1 字节，
   SOUNDCNT_H 的 bit14/15 是 NDS 的东西，GBA 上没有 16 位模式——置了它会
   按字节吃 16 位数据，音高直接掉一半，实测 440Hz 变 220Hz）。
   所以“更清楚”只能靠进 DAC 之前那一步：把 16 位源到 8 位的截断换成
   一阶误差反馈（噪声整形），顺带把音量曲线也放到 16 位域里做。
   0 = 标准（v0.6.16 的老行为：硬截断 + 8 位音量表）
   1 = 高保真（16 位域音量 + 噪声整形量化，小音量细节不再被抹成静音）
   MUSIC.CFG 的 bit7 存的就是 opt_hifi。 */
static u8 opt_hifi = 1;
/* 噪声整形的残留误差，换曲/跳转时清零，避免开局带一个直流台阶。 */
static int ns_err;
/* 上次写盘是否成功；失败时设置页直接写红字，不再“看起来保存了其实没存”。 */
static u8 settings_save_failed = 0;
static u8 settings_err;      /* 最近一次写卡失败的原因码 */
static u8 settings_err_path; /* 0 = Music/MUSIC.CFG，1 = 根目录 MUSIC.CFG */
#define SAVE_VERIFY   0xF0   /* 写了但回读不一致 */
#define SAVE_WRITE    0xF1   /* f_write 失败/短写 */
#define SAVE_SYNC     0xF2   /* f_truncate/f_sync 失败 */
#define SAVE_CLOSE    0xF3   /* f_close 失败 */
#define SAVE_READBACK 0xF4   /* 回读打不开/读不到 */

static u16 timer_reload(u32 rate);
static void cd_sprite_latch(void);
static void cd_sprite_build(int R);
static void cd_sprite_hide(void);
static void cd_sprite_show(int cx, int cy, int r);
static void cd_rot_present(void);
static void draw_ui(void);
static void make_title(void);
static void draw_text(int x, int y, const char *s, u16 c);
static void wait_vblank(void);
static void timer_poll(void);
static void qm_latch_poll(void);  /* v0.7.7 快捷键锁存（定义见快捷菜单段） */
static void draw_hex32(int x, int y, u32 v);
static void putpix(int x, int y, u16 c);
static void draw_char(int x, int y, char ch, u16 c);
static int next_free_bank(void);
static void fill_reset_state(void);
/* ---- four-bank PCM ring ---- */
#define PCM_BANKS 6
#define RING_WORDS (PCM_BLOCK * PCM_BANKS / 4)
/* Timer1 counts sample clocks cascaded from Timer0, so one bank lasts exactly
   PCM_BLOCK samples.  Keep the reload in sync with the bank size. */
#define TM1_RELOAD ((u16)(65536u - PCM_BLOCK))
#define TM1_MASK   ((u32)(PCM_BLOCK - 1))
#define FILL_CHUNK 256
u8 pcm_buf[PCM_BANKS][PCM_BLOCK] __attribute__((aligned(32)));
u32 bank_len[PCM_BANKS];
u32 bank_start[PCM_BANKS];
volatile u8 bank_ready[PCM_BANKS];
volatile u8 bank_end[PCM_BANKS];
volatile u8 bank_playing;
volatile u8 audio_playing;
volatile u8 audio_done;
volatile u8 audio_paused;
static u8 audio_end_reported;
volatile u16 irq_count;
volatile u8 bank_starved;

typedef struct {
  u32 data_off;
  u32 data_size;
  u32 rate;
  u32 samples;
  u16 channels;
  u16 bits;
} WavInfo;

static FIL wavfile;
static WavInfo wav;
/* 1408 是卡读扇区整数倍的老尺寸；16 位源 + 噪声整形的取数路径每个样本都要
   过一次转换，读卡调用次数直接落在关键路径上，放大到 4096 明显减少 f_read
   次数（SuperCard 上一次 1 KiB 读大约 47k cycle）。 */
static u8 inbuf[1024]; /* wav_refill 每次最多读1KiB，2048足够（v0.6.24 省2KiB给曲库） */
static u32 wav_read;
static u32 in_pos;
static u32 in_frames;
static u32 frame_bytes;
static int wav_eof;
static u8 pcm_preload_valid;
static int pcm_preload_sel = -1;
static u16 preload_key_hit;

/* ---- cover / lrc ---- */
/* v0.7.0：封面缓冲与阅读器缓冲分时复用同一块 EWRAM（阅读时不用封面，
   回播放器时封面重新加载）。cover_storage 必须是全局符号，链接脚本
   把阅读器的 .bss 叠到它的地址上。大小 28800 >= 阅读器 bss 约 19.2KB。 */
u8 cover_storage[COVER_W * COVER_H * 2] __attribute__((aligned(32), used));
#define cover_buf ((u16*)cover_storage)
static u8 map72[72], map64[64], map72y[72], map64y[64];
static u8 cover_loaded;
static int cover_cache_sel = -1;
static u8 cover_cache_valid;
static char lrc_buf[5120];
typedef struct { u32 ms; u16 off; } LrcLine;
static LrcLine lrc_lines[160];
static int lrc_n;
static u8 lrc_loaded;
static int lyric_page_start(int cur) {
  if (cur < 0) return 0;
  int p = (cur / 4) * 4;
  if (lrc_n > 5 && p > lrc_n - 5) p = lrc_n - 5;
  if (p < 0) p = 0;
  return p;
}
static char song_title[96];
static char side_path[160];

/* ---- ui ---- */
static int view;
static int g_last_view = -1;
static u8 screen_off;
static u32 cd_angle;
static u32 cd_spin_frame;
#define CD_ROT_MAX_R 48
/* One column wider than 2r: a 2r stride cannot hold dx in [-r, r], and the
   missing column is what left a black pixel notch on the right edge of the
   platter after the first rotated frame. */
#define CD_ROT_STRIDE(r) ((r) * 2 + 1)
static u16 cd_rot_buf[CD_ROT_STRIDE(CD_ROT_MAX_R) * CD_ROT_STRIDE(CD_ROT_MAX_R)];
static u8 cd_rot_pending;
static s16 cd_rot_cx, cd_rot_cy, cd_rot_r;
/* Half width of the disc at each row, cached per radius.  The old code called
   isqrt32() about 300 times per rotated frame (two rim passes plus one per
   scanline in the present), which on real hardware ate a big slice of the
   frame the audio refill needed. */
static s16 cd_half_tab[CD_ROT_MAX_R * 2 + 1];
static s16 cd_half2_tab[CD_ROT_MAX_R * 2 + 1];
static s16 cd_hole_tab[CD_ROT_MAX_R * 2 + 1];
static int cd_half_r = -1;
static int cd_hole_h = -1;
static int cd_hole_r = -1;
static u16 spec[12];
static int spec_drawn[12];
static int g_lyric_page = -1;
static int g_lyric_cur = -2;
static int ui_tick;

/* ---- tiny font helpers ---- */
static u8 rd8(const u8 *p) { return *p; }
static u16 rd16(const u8 *p) { return (u16)(p[0] | (p[1] << 8)); }
static u16 rd16be(const u8 *p) { return (u16)((p[0] << 8) | p[1]); }
static u32 rd32(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }

static int utf8_decode(const char **pp) {
  const u8 *p = (const u8*)*pp;
  int c = *p++;
  if (c < 0x80) { *pp = (const char*)p; return c; }
  if ((c & 0xE0) == 0xC0) { int r=((c&0x1F)<<6)|(*p++&0x3F); *pp=(const char*)p; return r; }
  if ((c & 0xF0) == 0xE0) { int r=((c&0x0F)<<12)|((p[0]&0x3F)<<6)|(p[1]&0x3F); p+=2; *pp=(const char*)p; return r; }
  if ((c & 0xF8) == 0xF0) { int r=((c&7)<<18)|((p[0]&0x3F)<<12)|((p[1]&0x3F)<<6)|(p[2]&0x3F); p+=3; *pp=(const char*)p; return r; }
  *pp = (const char*)p; return '?';
}

static const u8 *font12_find(int cp) {
  const u8 *base = FONT12_BASE;
  if (base[0] != 'F' || base[1] != '1' || base[2] != '2' || base[3] != 'U') return 0;
  u32 n = rd32(base + 4);
  u32 lo = 0, hi = n;
  while (lo < hi) {
    u32 mid = (lo + hi) >> 1;
    const u8 *e = base + 8 + mid * 28;
    u32 v = rd32(e);
    if (v == (u32)cp) return e + 4;
    if (v < (u32)cp) lo = mid + 1; else hi = mid;
  }
  return 0;
}

static int glyph12_advance(int cp, const u8 *g) {
  if (cp >= 128) return 12;
  if (cp < 32) return 4;
  if (cp == ' ') return 5;
  int maxc = -1;
  for (int row = 0; row < 12; row++) {
    u16 bits = rd16be(g + row * 2);
    for (int col = 11; col >= 0; col--)
      if (bits & (0x8000 >> col)) { if (col > maxc) maxc = col; break; }
  }
  return maxc < 0 ? 4 : maxc + 3;
}

/* v0.7.7：字形先拷进 RAM 再画。旧版每字在 ROM 字库里二分查找+
   算字宽+逐像素 putpix 三趟读 ROM，列表一行重绘要 190 扫描线，
   扫描线扫过中间态就是蓝条闪烁。缓存查找结果与字宽，字形拷到
   栈上后直写 VRAM，像素与旧版逐点一致。 */
static void draw_glyph12_ram(int x, int y, const u8 *g, u16 c) {
  if ((unsigned)x <= 228 && (unsigned)y <= 148 &&
      y >= g_clip_y0 && y + 11 <= g_clip_y1) {
    volatile u16 *p = VRAM + y * 240 + x;
    for (int row = 0; row < 12; row++) {
      u16 bits = rd16be(g + row * 2);
      volatile u16 *q = p;
      while (bits) {
        if (bits & 0x8000) *q = c;
        bits <<= 1;
        q++;
      }
      p += 240;
    }
    return;
  }
  for (int row = 0; row < 12; row++) {
    u16 bits = rd16be(g + row * 2);
    for (int col = 0; col < 12; col++)
      if (bits & (0x8000 >> col)) putpix(x + col, y + row, c);
  }
}
static void draw_glyph12(int x, int y, const u8 *g, u16 c) {
  u8 buf[24];
  memcpy(buf, g, 24);
  draw_glyph12_ram(x, y, buf, c);
}
#define GLYPH_CACHE_N 8
static int glyph_cache_cp[GLYPH_CACHE_N];
static u8 glyph_cache_adv[GLYPH_CACHE_N];
static u8 glyph_cache_bmp[GLYPH_CACHE_N][24];  /* 位图缓存，命中零 ROM 读 */

static int draw_utf8(int x, int y, const char *s, u16 c, int maxx) {
  while (*s) {
    int cp = utf8_decode(&s);
    if (cp == '\n') { y += 12; x = 0; continue; }
    int slot = cp & (GLYPH_CACHE_N - 1);
    int w;
    const u8 *bmp = 0;
    if (glyph_cache_cp[slot] == cp && glyph_cache_adv[slot]) {
      w = glyph_cache_adv[slot];
      bmp = glyph_cache_bmp[slot];
    } else {
      const u8 *g = font12_find(cp);
      if (g) {
        memcpy(glyph_cache_bmp[slot], g, 24);
        w = glyph12_advance(cp, glyph_cache_bmp[slot]);
        glyph_cache_cp[slot] = cp;
        glyph_cache_adv[slot] = (u8)w;
        bmp = glyph_cache_bmp[slot];
      } else w = 8;
    }
    if (x + w > maxx) break;
    if (bmp) draw_glyph12_ram(x, y, bmp, c);
    else draw_char(x, y, '?', c);
    x += w;
  }
  return x;
}

static void draw_glyph12_clip(int x, int y, const u8 *g, u16 c, int l, int r) {
  for (int row = 0; row < 12; row++) {
    u16 bits = rd16be(g + row * 2);
    for (int col = 0; col < 12; col++) {
      int px = x + col;
      if (px >= l && px < r && (bits & (0x8000 >> col))) putpix(px, y + row, c);
    }
  }
}

static void draw_utf8_clip_n(int x, int y, const char *s, int n, u16 c, int l, int r) {
  const char *end = s + n;
  while (s < end && *s) {
    const char *p = s;
    int cp = utf8_decode(&s);
    const u8 *g = font12_find(cp);
    int w = g ? glyph12_advance(cp, g) : 8;
    if (x >= r) break;
    if (x + w > l) {
      if (g) draw_glyph12_clip(x, y, g, c, l, r);
      else if (x >= l && x + 8 <= r) draw_char(x, y, '?', c);
    }
    x += w;
    (void)p;
  }
}
static void draw_utf8_clip(int x, int y, const char *s, u16 c, int l, int r) {
  draw_utf8_clip_n(x, y, s, (int)strlen(s), c, l, r);
}

static int text_width_utf8(const char *s, int maxw) {
  int x = 0;
  while (*s) {
    int cp = utf8_decode(&s);
    const u8 *g = font12_find(cp);
    x += g ? glyph12_advance(cp, g) : 8;
    if (x > maxw) break;
  }
  return x;
}

static void draw_utf8_center(int y, const char *s, u16 c) {
  int w = text_width_utf8(s, 236);
  int x = (240 - w) / 2;
  if (x < 2) x = 2;
  draw_utf8(x, y, s, c, 238);
}

static void draw_utf8_wrap(int x, int y, const char *s, int maxx, int maxy, int lh, u16 c) {
  int cx = x;
  while (*s && y + 12 <= maxy) {
    const char *p = s;
    int cp = utf8_decode(&s);
    if (cp == '\n') { cx = x; y += lh; continue; }
    const u8 *g = font12_find(cp);
    int w = g ? glyph12_advance(cp, g) : 8;
    if (cx + w > maxx) { cx = x; y += lh; if (y + 12 > maxy) break; }
    if (g) draw_glyph12(cx, y, g, c); else draw_char(cx, y, '?', c);
    cx += w;
    (void)p;
  }
}

/* ---- basic drawing ---- */
static void putpix(int x, int y, u16 c) {
  if ((unsigned)x < 240 && (unsigned)y < 160 && y >= g_clip_y0 && y <= g_clip_y1)
    VRAM[y * 240 + x] = c;
}
static void fill_rect(int x, int y, int w, int h, u16 c) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > 240) w = 240 - x;
  if (y + h > 160) h = 160 - y;
  if (y < g_clip_y0) { h -= (g_clip_y0 - y); y = g_clip_y0; }
  if (y + h > g_clip_y1 + 1) h = (g_clip_y1 + 1) - y;
  if (w <= 0 || h <= 0) return;
  volatile u16 *p = VRAM + y * 240 + x;
  /* v0.7.7：宽矩形用 DMA3 固定源填充。逐像素 CPU 写 VRAM 太慢，
     列表移动重绘要 100+ 扫描线，扫描线扫过擦除中间态就是蓝条
     闪烁的根源之一。DMA3 与音频 DMA1 不冲突，CD 呈现用 DMA3
     时都等传输完成，不会并发。 */
  if (w >= 16) {
    volatile u16 src = c;
    for (int yy = 0; yy < h; yy++) {
      REG_DMA3CNT = 0;
      REG_DMA3SAD = (u32)&src;
      REG_DMA3DAD = (u32)p;
      REG_DMA3CNT = 0x81000000u | (u32)w;  /* 使能+源固定+16位+立即 */
      while (REG_DMA3CNT & 0x80000000u) { }
      p += 240;
    }
    return;
  }
  for (int yy = 0; yy < h; yy++) {
    volatile u16 *q = p;
    for (int xx = 0; xx < w; xx++) *q++ = c;
    p += 240;
  }
}
static void clear(u16 c) { toast_x = -1; fill_rect(0, 0, 240, 160, c); }
static void draw_char(int x, int y, char ch, u16 c) {
  if (ch < 32 || ch > 126) ch = '?';
  const unsigned char *g = font8[(int)ch - 32];
  for (int row = 0; row < 8; row++) {
    unsigned char bits = g[row];
    for (int col = 0; col < 8; col++)
      if (bits & (0x80 >> col)) putpix(x + col, y + row, c);
  }
}
static void draw_text(int x, int y, const char *s, u16 c) {
  draw_utf8(x, y, s, c, 240);
}

HOT_IWRAM static void wait_vblank(void) {
  /* Present inside VBlank and burn the remainder of it, so consecutive calls
     are exactly one video frame apart.  The old code waited for VBlank to end
     and then for the next one, which cost a whole extra frame whenever the
     loop happened to land inside VBlank (measured: 1.19 frames/iteration). */
  while (REG_VCOUNT < 160) { timer_poll(); }
  cd_rot_present();
  cd_sprite_latch();
  while (REG_VCOUNT >= 160) { timer_poll(); }
}

/* v0.7.7：等到消隐期开始（VCOUNT>=160）就返回，不烧完整个消隐期。
   列表移动重绘在消隐期内完成，扫描线扫不到擦除中间态，蓝条不闪。
   已在消隐期内则立即返回。等待期间 timer_poll 照常换 bank。 */
HOT_IWRAM static void wait_vblank_start(void) {
  while (REG_VCOUNT < 160) { timer_poll(); }
}

/* TRUE blank: mode 0 with every layer off and a black backdrop.  The old
   0x0080 forced-blank bit leaves the LCD white on hardware. */
static void screen_sleep(void) {
  cd_rot_pending = 0;
  REG_BGPD = 0x0000;
  REG_DISPCNT = 0x0000;
}

static void screen_wake(void) {
  REG_BGPD = C_BG;
  REG_DISPCNT = 0x0403;
}

/* ---- cover ---- */
static void cover_placeholder(void) {
  for (int y = 0; y < COVER_H; y++)
    for (int x = 0; x < COVER_W; x++) {
      u16 v = (u16)(((y * 31 / COVER_H) << 10) | ((x * 31 / COVER_W) << 5) | 8);
      cover_buf[y * COVER_W + x] = v;
    }
}

static void draw_cover(int x, int y, int w, int h) {
  if (!cover_loaded) {
    fill_rect(x, y, w, h, C_PANEL);
    draw_utf8(x + 4, y + h / 2 - 6, "无封面", C_DIM, x + w - 4);
    return;
  }
  if (w == COVER_W && h == COVER_H) {
    for (int dy = 0; dy < h; dy++)
      for (int dx = 0; dx < w; dx++)
        putpix(x + dx, y + dy, cover_buf[dy * COVER_W + dx]);
    return;
  }
  if (w == 72 && h == 72) {
    for (int dy = 0; dy < 72; dy++)
      for (int dx = 0; dx < 72; dx++)
        putpix(x + dx, y + dy, cover_buf[map72y[dy] * COVER_W + map72[dx]]);
    return;
  }
  if (w == 64 && h == 64) {
    for (int dy = 0; dy < 64; dy++)
      for (int dx = 0; dx < 64; dx++)
        putpix(x + dx, y + dy, cover_buf[map64y[dy] * COVER_W + map64[dx]]);
    return;
  }
  for (int dy = 0; dy < h; dy++) {
    int sy = dy * COVER_H / h;
    for (int dx = 0; dx < w; dx++) {
      int sx = dx * COVER_W / w;
      putpix(x + dx, y + dy, cover_buf[sy * COVER_W + sx]);
    }
  }
}

static void make_sidecar(char *out, const char *path, const char *ext) {
  int dot = -1;
  for (int i = 0; path[i]; i++) if (path[i] == '.') dot = i;
  int n = (dot >= 0) ? dot : (int)strlen(path);
  if (n > 150) n = 150;
  memcpy(out, path, n);
  out[n] = 0;
  strcpy(out + n, ext);
}

static void load_cover(void) {
  int cidx = (play_idx >= 0) ? play_idx : sel;
  if (cover_cache_valid && cover_cache_sel == cidx) return;
  FIL f;
  for (int i = 0; i < 72; i++) { map72[i] = (u8)(i * COVER_W / 72); map72y[i] = (u8)(i * COVER_H / 72); }
  for (int i = 0; i < 64; i++) { map64[i] = (u8)(i * COVER_W / 64); map64y[i] = (u8)(i * COVER_H / 64); }
  UINT br = 0;
  cover_loaded = 0;
  cover_placeholder();

  char song_path[160];
  make_song_path(song_path, cidx);
  make_sidecar(side_path, song_path, ".RAW");
  if (f_open(&f, side_path, FA_READ) == FR_OK) {
    if (f_read(&f, cover_buf, (COVER_W * COVER_H * 2), &br) == FR_OK && br == (COVER_W * COVER_H * 2)) cover_loaded = 1;
    f_close(&f);
  }
  if (!cover_loaded && songs[cidx].dir) {
    /* 子文件夹专辑封面优先于全局封面 */
    strcpy(side_path, MUSIC_DIR "/");
    strcat(side_path, dir_name(songs[cidx].dir));
    strcat(side_path, "/COVER.RAW");
    if (f_open(&f, side_path, FA_READ) == FR_OK) {
      if (f_read(&f, cover_buf, (COVER_W * COVER_H * 2), &br) == FR_OK && br == (COVER_W * COVER_H * 2)) cover_loaded = 1;
      f_close(&f);
    }
  }
  if (!cover_loaded) {
    if (f_open(&f, MUSIC_DIR "/COVER.RAW", FA_READ) == FR_OK) {
      if (f_read(&f, cover_buf, (COVER_W * COVER_H * 2), &br) == FR_OK && br == (COVER_W * COVER_H * 2)) cover_loaded = 1;
      f_close(&f);
    }
  }
  cover_cache_sel = cidx;
  cover_cache_valid = 1;
}

/* ---- lrc ---- */
static int parse_time(const char *p, u32 *ms) {
  int mm = 0, ss = 0, frac = 0, n = 0;
  while (*p >= '0' && *p <= '9') { mm = mm * 10 + (*p++ - '0'); n++; }
  if (*p != ':' || !n) return 0;
  p++;
  n = 0;
  while (*p >= '0' && *p <= '9') { ss = ss * 10 + (*p++ - '0'); n++; }
  if (!n) return 0;
  if (*p == '.') {
    p++; int d = 0;
    while (*p >= '0' && *p <= '9' && d < 3) { frac = frac * 10 + (*p++ - '0'); d++; }
    while (d++ < 3) frac *= 10;
  }
  *ms = (u32)mm * 60000u + (u32)ss * 1000u + (u32)frac;
  return 1;
}

static void lrc_add(u32 ms, u16 off) {
  if (lrc_n >= 160) return;
  int i = lrc_n;
  while (i > 0 && lrc_lines[i - 1].ms > ms) { lrc_lines[i] = lrc_lines[i - 1]; i--; }
  lrc_lines[i].ms = ms;
  lrc_lines[i].off = off;
  lrc_n++;
}

static void load_lrc(void) {
  FIL f;
  UINT br = 0;
  lrc_loaded = 0; lrc_n = 0;
  lrc_buf[0] = 0;

  char song_path[160];
  make_song_path(song_path, (play_idx >= 0) ? play_idx : sel);
  make_sidecar(side_path, song_path, ".LRC");
  if (f_open(&f, side_path, FA_READ) != FR_OK) {
    make_sidecar(side_path, song_path, ".lrc");
    if (f_open(&f, side_path, FA_READ) != FR_OK) return;
  }
  f_read(&f, lrc_buf, sizeof(lrc_buf) - 1, &br);
  f_close(&f);
  lrc_buf[br] = 0;
  lrc_loaded = 1;

  char *p = lrc_buf;
  if ((u8)p[0] == 0xEF && (u8)p[1] == 0xBB && (u8)p[2] == 0xBF) p += 3;
  while (*p) {
    char *line = p;
    while (*p && *p != '\n') p++;
    if (*p) *p++ = 0;
    int L = (int)strlen(line);
    while (L > 0 && (line[L-1] == '\r' || line[L-1] == ' ')) line[--L] = 0;
    char *q = line;
    while (*q == ' ' || *q == '\t') q++;
    if (*q != '[') continue;
    char *text = q;
    while (*text == '[') {
      char *e = text + 1;
      while (*e && *e != ']') e++;
      if (!*e) break;
      u32 ms;
      if (parse_time(text + 1, &ms)) {
        char *tx = e + 1;
        while (*tx == ' ' || *tx == '\t') tx++;
        lrc_add(ms, (u16)(tx - lrc_buf));
      }
      text = e + 1;
      while (*text == ' ' || *text == '\t') text++;
    }
  }
}

static int lrc_current(u32 ms) {
  int cur = -1;
  for (int i = 0; i < lrc_n; i++) {
    if (lrc_lines[i].ms <= ms) cur = i; else break;
  }
  return cur;
}

/* ---- audio ---- */
static void start_dma(int b) {
  REG_DMA1CNT_H = 0;
  REG_DMA1SAD = (u32)pcm_buf[b];
  REG_DMA1DAD = 0x040000A0;
  REG_DMA1CNT_L = (u16)(bank_len[b] >> 2);
  /* enable + special timing + 32-bit + fixed FIFO destination + repeat.
     Repeat is required for direct sound: without it DMA stops at the end of
     the first 32 KiB bank and the FIFO underruns (audible ticking). */
  REG_DMA1CNT_H = 0xB640;
}

extern u8 audio_sw_start[];
extern u8 audio_sw_end[];

static void irq_install(void) {
  u8 *dst = (u8*)0x03004000;
  u32 n = (u32)(audio_sw_end - audio_sw_start);
  for (u32 i = 0; i < n; i++) dst[i] = audio_sw_start[i];
  *(volatile u32*)0x03007FFC = 0x03004000;
  REG_IE = 0;
  REG_IF = 0xFFFF;
  REG_IME = 1;
}
static void audio_start(void) {
  /* 位深必须在第一次填充之前定下来：bank 里存的是 8 位无符号还是 16 位有符号，
     DMA 的 FIFO 用法完全取决于 SOUNDCNT_H 的 bit14。 */
  REG_IME = 0;
  REG_SOUNDCNT_X = 0;
  REG_SOUNDCNT_L = 0x1177;
  REG_SOUNDCNT_H = 0;
  REG_DMA1CNT_H = 0;
  REG_IE = IRQ_TIMER1;
  REG_TM0CNT_L = timer_reload(wav.rate);
  REG_TM0CNT_H = 0;
  REG_TM1CNT_H = 0;
  REG_TM1CNT_L = TM1_RELOAD;
  REG_IF = 0xFFFF;
  REG_IE = 0;
  bank_playing = 0;
  audio_done = 0;
  audio_end_reported = 0;
  audio_paused = 0;
  audio_playing = 1;
  start_dma(0);
  REG_IME = 1;
  REG_SOUNDCNT_H = 0x0B0E;
  REG_SOUNDCNT_X = 0x80;
  REG_TM1CNT_H = 0x00C4;
  REG_TM0CNT_H = 0x0080;
  /* Hand bank switching to the Timer1 vector.  Polling the flag from the main
     loop switched banks up to one frame late, so every 0.5 s the DMA replayed
     its whole bank once - heard on hardware as a click/burst of noise, and
     much worse on pages that take longer to draw (the CD page). */
  REG_IE = IRQ_TIMER1;
}

static void audio_stop(void) {
  audio_playing = 0;
  audio_paused = 0;
  REG_IME = 0;
  REG_DMA1CNT_H = 0;
  REG_TM1CNT_H = 0;
  REG_TM0CNT_H = 0;
  REG_SOUNDCNT_X = 0;
  REG_IE = 0;
  REG_IF = IRQ_TIMER1;
}

static void seek_to(u32 target);
static u32 current_samples(void);
static u32 pause_pos;

static void set_paused(int p) {
  if (!audio_playing) return;
  if (p) {
    pause_pos = current_samples();
    REG_IE = 0;
    REG_IF = IRQ_TIMER1;
    REG_DMA1CNT_H = 0;
    REG_TM0CNT_H = 0;
    REG_SOUNDCNT_X = 0;
    audio_paused = 1;
  } else {
    audio_paused = 0;
    seek_to(pause_pos);
  }
}

static u16 timer_reload(u32 rate) {
  if (rate < 4000) rate = 4000;
  if (rate > 65535) rate = 65535;
  u32 cycles = 16777216u / rate;
  if (cycles < 1) cycles = 1;
  if (cycles > 65535) cycles = 65535;
  return (u16)(65536u - cycles);
}

static int wav_open(const char *path, WavInfo *w) {
  ns_err = 0;
  if (f_open(&wavfile, path, FA_READ) != FR_OK) return 0;
  u32 fsize = (u32)f_size(&wavfile);
  u8 h[512];
  UINT br = 0;
  if (f_read(&wavfile, h, sizeof(h), &br) != FR_OK || br < 44 ||
      memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) {
    f_close(&wavfile);   /* v0.7.2：失败必须关句柄，旧版漏关 */
    return 0;
  }
  memset(w, 0, sizeof(*w));
  /* 逐 chunk 扫描（data 可在 512 字节之后，如带大 LIST/封面元数据）。
     v0.7.2：sz 不设防时 off+=8+sz 可 u32 回绕成死循环（构造 WAV
     选中即冻死），每步都与文件大小比对并限制 chunk 数。 */
  u32 off = 12;
  for (int iter = 0; iter < 64 && off + 8 <= fsize; iter++) {
    u8 ch[8];
    if (off + 8 <= br) {
      memcpy(ch, h + off, 8);
    } else {
      UINT r2 = 0;
      if (f_lseek(&wavfile, off) != FR_OK ||
          f_read(&wavfile, ch, 8, &r2) != FR_OK || r2 < 8) break;
    }
    u32 sz = rd32(ch + 4);
    if (!memcmp(ch, "fmt ", 4) && sz >= 16 && off + 24 <= fsize) {
      u8 fm[16]; UINT r2 = 0;
      if (off + 24 <= br) memcpy(fm, h + off + 8, 16);
      else if (f_lseek(&wavfile, off + 8) != FR_OK ||
               f_read(&wavfile, fm, 16, &r2) != FR_OK || r2 < 16) break;
      w->channels = rd16(fm + 2);
      w->rate = rd32(fm + 4);
      w->bits = rd16(fm + 14);
    } else if (!memcmp(ch, "data", 4)) {
      w->data_off = off + 8;
      w->data_size = sz;
      break;
    }
    if (sz > fsize) break;                 /* 尺寸不可能超过文件本身 */
    u32 adv = 8 + sz + (sz & 1);
    if (adv < 8 || off + adv < off) break; /* 回绕守卫 */
    off += adv;
  }
  if (!w->data_off || w->data_off >= fsize ||
      w->rate < 4000 || w->rate > 65535 ||
      (w->bits != 8 && w->bits != 16) ||
      (w->channels != 1 && w->channels != 2)) {
    f_close(&wavfile);
    return 0;
  }
  if (w->data_size == 0 || w->data_size > fsize - w->data_off)
    w->data_size = fsize - w->data_off;

  frame_bytes = (u32)w->channels * (w->bits / 8);
  if (!frame_bytes) { f_close(&wavfile); return 0; }
  w->samples = w->data_size / frame_bytes;
  f_lseek(&wavfile, w->data_off);
  wav_read = 0;
  in_pos = 0;
  in_frames = 0;
  wav_eof = 0;
  return 1;
}

static int wav_refill_frames(void) {
  if (wav_eof) return 0;
  if (wav_read >= wav.data_size) { wav_eof = 1; return 0; }
  /* 每次最多从卡上读 1 KiB：原来一口气读满 4 KiB，那一帧的读卡时间全堆在
     一起，CD 页上就是肉眼可见的一顿。总量不变，只是摊匀到更多帧里。 */
  UINT want = 1024;
  UINT remain = wav.data_size - wav_read;
  if (want > remain) want = remain;
  want -= want % frame_bytes;
  if (!want) { wav_eof = 1; return 0; }
  UINT br = 0;
  if (f_read(&wavfile, inbuf, want, &br) != FR_OK || !br) {
    wav_eof = 1;
    return 0;
  }
  wav_read += br;
  in_pos = 0;
  in_frames = br / frame_bytes;
  if (!in_frames) { wav_eof = 1; return 0; }
  return 1;
}

/* 音量曲线 v0.7.3 重调（真机反馈：最大档音质很差）。
   旧曲线：预增益 1.3x/1.8x + 软拐点(T=104/27000) + 向上压缩 k=0.35/0.75。
   转码歌曲峰值本就约 -1dBFS，旧最大档把中段大幅推满：离线仿真
   -6dBFS 正弦 THD 10.1%、0dBFS 26.5%，峰值处斜率只剩约 0.004，
   波形顶被压成平台，这就是听感差的根源。
   新曲线：归一化 tanh 软饱和 y = tanh(g*x)/tanh(g)，
   加大 g=1.35、最大 g=1.85。端点 y(1)=1 不硬削波，峰值处斜率
   0.36/0.16（波形顶仍有形状），小信号增益 1.54x/1.94x。
   仿真：最大档 -6dBFS THD 10.1%->约5.9%、0dBFS 26.5%->约16%，
   类音乐信号 RMS 仍比标准档高约 5dB（详见测试记录）。
   tanh 用 11 次奇多项式拟合（Q14 系数，最大误差 <0.0003 FS），
   只在建表时算；每样本仍是查表、零除法，填充性能不变。
   标准档：所有路径严格恒等直通（16 位域/高保真/8 位 gain_lut）。
   v0.7.4 修正：旧 8 位 gain_lut 标准档带软拐点（|s|>104 压缩，
   峰值 127/128 被压到 115），非高保真的立体声/16 位路径峰值
   被悄悄削掉约 0.9dB；现改为恒等，标准档不再偷偷调小。 */
static int tanh_curve_q15(int a, int level) {
  /* a: 0..32767，返回 0..32767 */
  static const int coef[2][6] = {
    {25304, -15339, 10887, -6944, 3194, -719},      /* 加大 g=1.35 */
    {31830, -35749, 43968, -42334, 25363, -6696},   /* 最大 g=1.85 */
  };
  const int *c = coef[level - 1];
  long long x2 = ((long long)a * a) >> 15;          /* Q15 */
  long long b = c[5];
  b = c[4] + ((x2 * b) >> 15);
  b = c[3] + ((x2 * b) >> 15);
  b = c[2] + ((x2 * b) >> 15);
  b = c[1] + ((x2 * b) >> 15);
  b = c[0] + ((x2 * b) >> 15);                      /* Q14 */
  long long y = ((long long)a * b) >> 14;           /* Q15 */
  if (y > 32767) y = 32767;
  if (y < 0) y = 0;
  return (int)y;
}

static void build_gain_lut(void) {
  int level = vol_level > 2 ? 2 : vol_level;
  for (int i = 0; i < 256; i++) {
    int s = (i < 128) ? i : i - 256;
    int a = s < 0 ? -s : s;
    int y;
    if (level == 0) {
      y = a;   /* 标准档严格恒等（v0.7.4 去掉旧软拐点，见上） */
    } else {
      int x = a << 8;
      if (x > 32767) x = 32767;
      y = (tanh_curve_q15(x, level) + 128) >> 8;
      if (y > 127) y = 127;
    }
    gain_lut[i] = (u8)(int8_t)(s < 0 ? -y : y);
  }
  /* 16 位域同一套曲线，预先算成 4096 项（输入右移 4 位索引，
     覆盖 -32768..32767 全程），每样本只剩一次查表。标准档恒等。
     v0.7.3 修正：旧版右移 3 位，4096 项只覆盖半幅，|样本|>16388
     全部钳到表端常数——峰值约 -1dBFS 的歌曲大半波形顶被压平，
     这是加大/最大档音质差的主因（高保真路径同样中招）。 */
  for (int i = 0; i < 4096; i++) {
    int s = ((i - 2048) << 4) + 8;             /* -32760..32760 */
    int a = s < 0 ? -s : s;
    if (a > 32767) a = 32767;
    int y = (level == 0) ? a : tanh_curve_q15(a, level);
    gain_tab[i] = (s16)(s < 0 ? -y : y);
  }
  for (int i = 0; i < 256; i++) {
    int v = (i - 128) << 8;
    if (vol_level == 0) { hifi8_tab[i] = (s16)v; continue; }
    int idx = (v >> 4) + 2048;
    if (idx < 0) idx = 0;
    else if (idx > 4095) idx = 4095;
    hifi8_tab[i] = gain_tab[idx];
  }
  gain_lut_level = vol_level;
}

static void apply_volume(void) {
  if (gain_lut_level != vol_level) build_gain_lut();
}

/* 16 位域音量：查表（build_gain_lut 里按当前档位算好），每样本零除法。 */
static int gain16(int v) {
  if (vol_level == 0) return v;                /* 标准：原样直通 */
  int i = (v >> 4) + 2048;   /* v0.7.3：旧版 >>3 只覆盖半幅，见 build_gain_lut */
  if (i < 0) i = 0;
  else if (i > 4095) i = 4095;
  return gain_tab[i];
}

/* 一阶误差反馈量化：把上一帧截掉的余量补到这一帧再量化，量化噪声被推到
   高频（SP 喇叭和 32.768kHz 的 PWM 都放不出来），低电平细节不再被一刀切成 0。
   DAC 仍然吃 8 位有符号，这一层是软件里唯一能改善音质的地方。 */
static u8 quant8(int v) {
  int s = v + ns_err;
  int q = s >> 8;
  if (q > 127) q = 127;
  else if (q < -128) q = -128;
  ns_err = s - (q << 8);
  if (ns_err > 255) ns_err = 255;
  else if (ns_err < -255) ns_err = -255;
  return (u8)q;                 /* 补码即 DAC 要的有符号字节 */
}

/* 8 位无符号 -> 有符号就是翻最高位。标准音量档下 gain_lut 是恒等映射，
   所以整段可以 4 字节一字异或，不必逐字节查表。 */
static void xor80(u8 *dst, UINT n) {
  UINT i = 0;
  if (((u32)dst & 3u) == 0) {
    u32 *d32 = (u32*)dst;
    UINT n4 = n >> 2;
    for (UINT k = 0; k < n4; k++) d32[k] ^= 0x80808080u;
    i = n4 << 2;
  }
  for (; i < n; i++) dst[i] ^= 0x80;
}

/* 高保真取数：源帧（8/16 位、单/双声道）下混成单声道，16 位域调音量，
   再噪声整形量化成 1 字节。max 为字节数，返回写入字节数。
   v0.6.22 优化（输出与旧实现逐字节一致，测试记录里有等价性证明）：
   - 8 位单声道 + 标准音量 + ns_err==0：源样本放大到 16 位域是 (p-128)<<8，
     gain16 恒等，quant8 输入是 256 的整数倍、残差恒为 0，输出恰为 p^0x80。
     这正是转码工具的默认格式，走直读 + 字异或，和标准档一样便宜。
     （旧实现每字节约 40 条指令还要反复读写 in_pos/ns_err 全局量，
     这是"开高保真 CD 就卡、音乐还可能出问题"的根源。）
   - 8 位单声道 + 加大/最大音量：查预建的 hifi8_tab，量化残差放寄存器。
   - 其余格式：按 inbuf 段处理，状态量全部提为局部变量。 */
HOT_IWRAM static int wav_fill_hifi(u8 *dst, int max, int pad) {
  int out = 0;
  if (wav.bits == 8 && wav.channels == 1 && vol_level == 0 && ns_err == 0) {
    while (out < max && in_pos < in_frames) dst[out++] = inbuf[in_pos++] ^ 0x80;
    if (out < max && wav_read < wav.data_size) {
      UINT want = (UINT)(max - out), done = 0;
      UINT remain = wav.data_size - wav_read;
      if (want > remain) want = remain;
      if (f_read(&wavfile, dst + out, want, &done) == FR_OK && done) {
        wav_read += done;
        xor80(dst + out, done);
        out += (int)done;
      }
    }
    if (wav_read >= wav.data_size) wav_eof = 1;
    if (out < max) {
      wav_eof = 1;
      if (pad) { memset(dst + out, 0, (u32)(max - out)); return max; }
    }
    return out;
  }
  int e = ns_err;
  while (out < max) {
    if (in_pos >= in_frames) { if (!wav_refill_frames()) break; }
    int seg = (int)(in_frames - in_pos);
    if (seg > max - out) seg = max - out;
    const u8 *p = inbuf + in_pos * frame_bytes;
    if (wav.bits == 8 && wav.channels == 1) {
      for (int i = 0; i < seg; i++) {
        int v = hifi8_tab[p[i]] + e;
        int q = v >> 8;
        if (q > 127) q = 127; else if (q < -128) q = -128;
        e = v - (q << 8);
        if (e > 255) e = 255; else if (e < -255) e = -255;
        dst[out++] = (u8)q;
      }
    } else {
      int fb = (int)frame_bytes;
      for (int i = 0; i < seg; i++, p += fb) {
        int l, r;
        if (wav.bits == 8) {
          l = ((int)p[0] - 128) << 8;
          r = (wav.channels == 2) ? (((int)p[1] - 128) << 8) : l;
        } else {
          l = (int)(int16_t)rd16(p);
          r = (wav.channels == 2) ? (int)(int16_t)rd16(p + 2) : l;
        }
        int v = gain16((l + r) >> 1) + e;
        int q = v >> 8;
        if (q > 127) q = 127; else if (q < -128) q = -128;
        e = v - (q << 8);
        if (e > 255) e = 255; else if (e < -255) e = -255;
        dst[out++] = (u8)q;
      }
    }
    in_pos += (u32)seg;
  }
  ns_err = e;
  if (out < max) {
    wav_eof = 1;
    if (pad) { memset(dst + out, 0, (u32)(max - out)); return max; }
  }
  return out;
}

HOT_IWRAM static int wav_fill_block(u8 *dst, int max) {
  if (opt_hifi) return wav_fill_hifi(dst, max, 1);
  UINT done = 0;
  if (wav.bits == 8 && wav.channels == 1) {
    UINT want = (UINT)max;
    if (wav_read >= wav.data_size) { wav_eof = 1; }
    else {
      UINT remain = wav.data_size - wav_read;
      if (want > remain) want = remain;
      if (f_read(&wavfile, dst, want, &done) != FR_OK) done = 0;
      wav_read += done;
      if (vol_level == 0) xor80(dst, done);
      else for (UINT i = 0; i < done; i++) dst[i] = gain_lut[dst[i] ^ 0x80];
      if (wav_read >= wav.data_size) wav_eof = 1;
    }
    if (done < (UINT)max) { memset(dst + done, 0, (UINT)max - done); wav_eof = 1; }
    return max;
  }

  int out = 0;
  while (out < max) {
    if (in_pos >= in_frames) {
      if (!wav_refill_frames()) break;
    }
    const u8 *p = inbuf + in_pos * frame_bytes;
    int l, r;
    if (wav.bits == 8) {
      l = (int)p[0] - 128;
      r = (wav.channels == 2) ? (int)p[1] - 128 : l;
    } else {
      l = (int16_t)rd16(p);
      r = (wav.channels == 2) ? (int16_t)rd16(p + 2) : l;
      l >>= 8; r >>= 8;
    }
    dst[out++] = gain_lut[(u8)(int8_t)((l + r) >> 1)];
    in_pos++;
  }
  if (out < max) { memset(dst + out, 0, (UINT)max - out); wav_eof = 1; }
  return max;
}

/* Read at most max bytes of PCM, without padding.  The old wav_fill_block()
   always wrote a full block, which forced a whole 16-32 KiB card read inside
   one main-loop iteration (90 ms in the emulator, several hundred ms on real
   hardware) and that single burst was the audible "hitch" in the UI. */
HOT_IWRAM static int wav_fill_part(u8 *dst, int max) {
  if (max <= 0 || wav_eof) return 0;
  if (opt_hifi) return wav_fill_hifi(dst, max, 0);
  if (wav.bits == 8 && wav.channels == 1) {
    if (wav_read >= wav.data_size) { wav_eof = 1; return 0; }
    UINT want = (UINT)max, done = 0;
    UINT remain = wav.data_size - wav_read;
    if (want > remain) want = remain;
    if (f_read(&wavfile, dst, want, &done) != FR_OK) { wav_eof = 1; return 0; }
    wav_read += done;
    if (vol_level == 0) xor80(dst, done);
    else for (UINT i = 0; i < done; i++) dst[i] = gain_lut[dst[i] ^ 0x80];
    if (!done || wav_read >= wav.data_size) wav_eof = 1;
    return (int)done;
  }
  int out = 0;
  while (out < max) {
    if (in_pos >= in_frames) { if (!wav_refill_frames()) break; }
    const u8 *p = inbuf + in_pos * frame_bytes;
    int l, r;
    if (wav.bits == 8) {
      l = (int)p[0] - 128;
      r = (wav.channels == 2) ? (int)p[1] - 128 : l;
    } else {
      l = (int16_t)rd16(p);
      r = (wav.channels == 2) ? (int16_t)rd16(p + 2) : l;
      l >>= 8; r >>= 8;
    }
    dst[out++] = gain_lut[(u8)(int8_t)((l + r) >> 1)];
    in_pos++;
  }
  if (out < max) wav_eof = 1;
  return out;
}

static u8  fill_bank_i = 0xFF;   /* bank currently being filled, 0xFF = idle */
static u32 fill_pos;             /* bytes already written into it */
static u32 fill_start;           /* first sample index of that bank */

static void fill_reset_state(void) { fill_bank_i = 0xFF; fill_pos = 0; }

/* Fill one bank completely (used for the very first bank, seek and preload). */
static void fill_bank(int b) {
  u32 start = wav_read / frame_bytes;
  if (!(wav.bits == 8 && wav.channels == 1)) start -= (in_frames - in_pos);
  if (start > wav.samples) start = wav.samples;
  u32 n = 0;
  while (n < PCM_BLOCK) {
    int got = wav_fill_part(pcm_buf[b] + n, (int)(PCM_BLOCK - n));
    n += (u32)got;
    if (!got) break;
  }
  if (wav_eof && n < PCM_BLOCK) {
    for (u32 z = n; z < PCM_BLOCK; z++) pcm_buf[b][z] = 0;
    n = PCM_BLOCK;
  }
  if (n < 4) n = 4;
  bank_start[b] = start;
  bank_len[b] = n;
  bank_end[b] = wav_eof;
  bank_ready[b] = 1;
}

HOT_IWRAM static int banks_ahead(void) {
  int n = 0;
  for (int k = 1; k < PCM_BANKS; k++)
    if (bank_ready[(bank_playing + k) % PCM_BANKS]) n++;
  return n;
}

/* Time-sliced refill: at most `chunks` * FILL_CHUNK bytes per main-loop
   iteration.  ~1 KiB costs ~47k cycles on a SuperCard, i.e. under 3 ms, so a
   rotating CD keeps turning at 60 Hz while the next seconds are read in. */
HOT_IWRAM static void fill_step_ahead(int chunks, int target) {
  if (!audio_playing || audio_paused) return;
  for (int c = 0; c < chunks; c++) {
    qm_latch_poll();   /* v0.7.7：音频填充长耗时期间锁存快捷键 */
    if (fill_bank_i == 0xFF) {
      if (wav_eof) return;
      int ahead = banks_ahead();
      if (ahead >= target) return;              /* buffer is deep enough */
      int b = next_free_bank();
      if (b < 0) return;
      fill_bank_i = (u8)b;
      fill_pos = 0;
      fill_start = wav_read / frame_bytes;
      if (!(wav.bits == 8 && wav.channels == 1)) fill_start -= (in_frames - in_pos);
    }
    int want = (int)(PCM_BLOCK - fill_pos);
    if (want > FILL_CHUNK) want = FILL_CHUNK;
    int got = wav_fill_part(pcm_buf[fill_bank_i] + fill_pos, want);
    fill_pos += (u32)got;
    if (fill_pos >= PCM_BLOCK || wav_eof) {
      /* 曲尾：不足一块就补静音到整块。原来的做法是把剩下的字节当成一个
         bank（最少 4 字节）发布出去，DMA 会把那几个字节循环放 0.5 s，
         听感是曲末两秒的直流嗡声。补静音后尾巴是安静的。 */
      if (wav_eof && fill_pos < PCM_BLOCK) {
        u8 *tail = pcm_buf[fill_bank_i] + fill_pos;
        for (u32 z = fill_pos; z < PCM_BLOCK; z++) tail[z - fill_pos] = 0;
        fill_pos = PCM_BLOCK;
      }
      u32 len = fill_pos < 4 ? 4 : fill_pos;
      bank_start[fill_bank_i] = fill_start;
      bank_len[fill_bank_i] = len;
      bank_end[fill_bank_i] = wav_eof;
      bank_ready[fill_bank_i] = 1;
      fill_bank_i = 0xFF;
      if (wav_eof) return;
    }
    if (got < want) return;   /* short read: leave the rest for the next frame */
  }
}

HOT_IWRAM static void fill_step(int chunks) { fill_step_ahead(chunks, PCM_BANKS - 1); }

static void cancel_preload(void) {
  /* v0.7.0：后台播放中绝不能清 bank0 的 ready/关 wavfile。 */
  if (audio_playing) return;
  if (pcm_preload_valid) f_close(&wavfile);
  pcm_preload_valid = 0;
  pcm_preload_sel = -1;
  /* 预载的 bank0 一旦作废就不能再留 ready 标记：上一首的块还挂着 ready，
     下一首起播后 IRQ 会顺着环播到陈旧块上（真机反馈：退回音乐库选下一首，
     先播上一首、过一会才播选中的新歌）。 */
  bank_ready[0] = 0;
  bank_end[0] = 0;
  bank_len[0] = 0;
}

/* Read the first 32 KiB PCM bank while the list is idle.  The read is split
   into 4 KiB chunks and aborts as soon as a key is touched, so the list never
   swallows an early A press.  Pressing A after the preload starts DMA at once. */
static void preload_first_bank(void) {
  if (pcm_preload_sel == sel) return;  /* 已预载或已确认坏歌，不重试 */
  cancel_preload();
  char song_path[160];
  make_song_path(song_path, sel);
  if (!wav_open(song_path, &wav)) {
    pcm_preload_sel = sel;   /* v0.7.2：坏 WAV 光标停着时别每帧重试开卡 */
    return;
  }
  make_title();
  /* 预载只准备 bank0，其余 bank 的上一首残留状态全部作废。只清 0/1 时
     bank3..5 还挂着上一首的 ready，起播后会串播旧歌（v0.6.23 修）。 */
  for (int i = 0; i < PCM_BANKS; i++) {
    bank_ready[i] = 0;
    bank_end[i] = 0;
    bank_len[i] = 0;
    bank_start[i] = 0;
  }
  audio_done = 0;
  int off = 0;
  while (off < PCM_BLOCK) {
    wav_fill_block(pcm_buf[0] + off, 4096);
    off += 4096;
    if ((REG_KEYINPUT & 0x03FF) != 0x03FF) {
      preload_key_hit = (~REG_KEYINPUT) & 0x03FF;
      f_close(&wavfile);
      return;
    }
  }
  bank_len[0] = PCM_BLOCK;
  bank_end[0] = wav_eof;
  bank_ready[0] = 1;
  pcm_preload_valid = 1;
  pcm_preload_sel = sel;
}

HOT_IWRAM static u32 current_samples(void) {
  if (audio_done) return wav.samples;
  if (audio_paused) return pause_pos;
  u32 ticks = ((u32)REG_TM1CNT_L - TM1_RELOAD) & TM1_MASK;
  u32 p = bank_start[bank_playing] + ticks;
  if (p > wav.samples) p = wav.samples;
  return p;
}

/* 样本数->毫秒。直接 *1000 在 32.768kHz 约2分11秒就 u32 回绕，
   歌词会跳回开头（v0.7.2 修）。先除后乘，余数部分不会溢出。 */
static u32 samples_ms(u32 samples) {
  u32 rate = wav.rate ? wav.rate : 1;
  return (samples / rate) * 1000u + (samples % rate) * 1000u / rate;
}
static void seek_to(u32 target) {
  int was_paused = audio_paused;
  if (target > wav.samples) target = wav.samples;
  audio_stop();
  f_lseek(&wavfile, wav.data_off + target * frame_bytes);
  wav_read = target * frame_bytes;
  in_pos = in_frames = 0;
  wav_eof = 0;
  for (int i = 0; i < PCM_BANKS; i++) {
    bank_ready[i] = 0;
    bank_end[i] = 0;
    bank_len[i] = 0;
    bank_start[i] = target;
  }
  audio_done = 0;
  fill_reset_state();
  fill_bank(0);
  fill_bank(1);
  if (bank_len[0] < 4) {
    strcpy(status, "end");
    audio_playing = 0;
    return;
  }
  audio_start();
  if (was_paused) {
    REG_IE = 0; REG_SOUNDCNT_X = 0; audio_paused = 1;
    pause_pos = target;   /* v0.7.2：暂停中快进后恢复别跳回旧位置 */
  }
}

static void seek_rel(int sec) {
  s32 delta = (s32)(sec * (s32)wav.rate);
  s32 p = (s32)current_samples() + delta;
  if (p < 0) p = 0;
  if ((u32)p > wav.samples) p = wav.samples;
  seek_to((u32)p);
  strcpy(status, sec < 0 ? "seek -10s" : "seek +10s");
}

/* ---- time / title ---- */
static void fmt_time(char *out, u32 sec) {
  int m = (int)(sec / 60), s = (int)(sec % 60);
  out[0] = '0' + (m / 10) % 10;
  out[1] = '0' + m % 10;
  out[2] = ':';
  out[3] = '0' + (s / 10) % 10;
  out[4] = '0' + s % 10;
  out[5] = 0;
}

static void make_title(void) {
  int idx = (play_idx >= 0) ? play_idx : sel;
  if (read_title_at(songs[idx].title_off, song_title, sizeof(song_title))) return;
  song_base_name(idx, song_title, sizeof(song_title));
}

/* ================= themed UI ================= */
static int isqrt32(int v) {
  int r = 0;
  while ((r + 1) * (r + 1) <= v) r++;
  return r;
}

static void fill_round_rect(int x, int y, int w, int h, int r, u16 c) {
  if (r < 1) { fill_rect(x, y, w, h, c); return; }
  if (r * 2 > h) r = h / 2;
  if (r * 2 > w) r = w / 2;
  for (int yy = 0; yy < h; yy++) {
    int inset = 0;
    if (yy < r) {
      int dy = r - yy - 1;
      inset = r - isqrt32(r * r - dy * dy);
    } else if (yy >= h - r) {
      int dy = yy - (h - r);
      inset = r - isqrt32(r * r - dy * dy);
    }
    fill_rect(x + inset, y + yy, w - inset * 2, 1, c);
  }
}

static void vgrad(int x, int y, int w, int h, u16 c1, u16 c2) {
  int r1 = c1 & 31, g1 = (c1 >> 5) & 31, b1 = (c1 >> 10) & 31;
  int r2 = c2 & 31, g2 = (c2 >> 5) & 31, b2 = (c2 >> 10) & 31;
  for (int yy = 0; yy < h; yy++) {
    if (y + yy < g_clip_y0 || y + yy > g_clip_y1) continue;  /* v0.7.7 裁剪外不算 */
    int t = (h <= 1) ? 0 : yy * 32 / (h - 1);
    u16 c = (u16)((r1 + (r2 - r1) * t / 32) | ((g1 + (g2 - g1) * t / 32) << 5) | ((b1 + (b2 - b1) * t / 32) << 10));
    fill_rect(x, y + yy, w, 1, c);
  }
}

static void draw_circle(int cx, int cy, int r, u16 c) {
  for (int dy = -r; dy <= r; dy++) {
    if (cy + dy < g_clip_y0 || cy + dy > g_clip_y1) continue;  /* v0.7.7 */
    int w = isqrt32(r * r - dy * dy);
    fill_rect(cx - w, cy + dy, w * 2 + 1, 1, c);
  }
}

static void draw_circle_outline(int cx, int cy, int r, u16 c) {
  int x = r, y = 0, err = 1 - r;
  while (x >= y) {
    putpix(cx + x, cy + y, c); putpix(cx + y, cy + x, c);
    putpix(cx - y, cy + x, c); putpix(cx - x, cy + y, c);
    putpix(cx - x, cy - y, c); putpix(cx - y, cy - x, c);
    putpix(cx + y, cy - x, c); putpix(cx + x, cy - y, c);
    y++;
    if (err < 0) err += 2 * y + 1;
    else { x--; err += 2 * (y - x) + 1; }
  }
}

static void draw_line(int x0, int y0, int x1, int y1, u16 c) {
  int dx = x1 - x0, dy = y1 - y0;
  int n = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
  if (n < 1) n = 1;
  for (int i = 0; i <= n; i++) putpix(x0 + dx * i / n, y0 + dy * i / n, c);
}

static const int sin_q[64] = {
  0, 1606, 3196, 4756, 6270, 7723, 9102, 10394, 11585, 12665, 13623, 14449, 15137, 15679, 16069, 16305, 16384, 16305, 16069, 15679, 15137, 14449, 13623, 12665, 11585, 10394, 9102, 7723, 6270, 4756, 3196, 1606, 0, -1606, -3196, -4756, -6270, -7723, -9102, -10394, -11585, -12665, -13623, -14449, -15137, -15679, -16069, -16305, -16384, -16305, -16069, -15679, -15137, -14449, -13623, -12665, -11585, -10394, -9102, -7723, -6270, -4756, -3196, -1606
};
static int isin(int a) { return sin_q[a & 63]; }
static int icos(int a) { return sin_q[(a + 16) & 63]; }
/* 512 steps per revolution (0.7 degree per step) with linear interpolation
   between the 64 table entries.  v0.6.21 used 256 steps; combined with the
   update gating that read as stepping rather than spinning, especially in
   hi-fi mode where the refill used to eat the frame. */
static int isin_f(int a) {
  a &= 511;
  int i = (a >> 3) & 63, f = a & 7;
  int s0 = sin_q[i], s1 = sin_q[(i + 1) & 63];
  return s0 + (((s1 - s0) * f) >> 3);
}
static int icos_f(int a) { return isin_f(a + 128); }

/* ---- CD label as a hardware-rotated object ---- */
static u8 cd_sprite_ready;
static u8 cd_sprite_visible;
static u8 cd_sprite_dirty;
static s16 cd_sprite_cx, cd_sprite_cy, cd_sprite_r;
static int cd_sprite_art_r;

/* 128x128 8bpp hardware OBJ.  The artwork is built at exactly the wanted
   radius (46 px modern / 40 px retro), and the affine matrix only rotates
   it.  A 64x64 OBJ cannot show a radius-46 disc without a permanent gray
   gap; double-size 128x128 is the only square OBJ that can. */
static void cd_sprite_build(int R) {
  volatile u16 *dst = OBJ_VRAM;
  for (int i = 0; i < 128 * 64; i++) dst[i] = 0;
  cd_sprite_ready = 0;
  cd_sprite_art_r = R;
  if (!cover_loaded || R < 8 || R > 62) return;

  OBJ_PAL[0] = 0;
  for (int q = 0; q < 255; q++) {
    int r = ((q >> 5) & 7) * 31 / 7;
    int g = ((q >> 2) & 7) * 31 / 7;
    int b = (q & 3) * 31 / 3;
    OBJ_PAL[q + 1] = (u16)(r | (g << 5) | (b << 10));
  }

  for (int y = -R; y <= R; y++) {
    for (int x = -R; x <= R; x += 2) {
      u16 packed = 0;
      for (int k = 0; k < 2; k++) {
        int xx = x + k;
        int d2 = xx * xx + y * y;
        u8 idx = 0;
        if (d2 <= R * R && d2 >= 8 * 8) {
          int sx = 60 + xx * COVER_W / (2 * R);
          int sy = 60 + y * COVER_H / (2 * R);
          if (sx < 0) sx = 0; else if (sx >= COVER_W) sx = COVER_W - 1;
          if (sy < 0) sy = 0; else if (sy >= COVER_H) sy = COVER_H - 1;
          u16 c = cover_buf[sy * COVER_W + sx];
          int q = (((c & 31) >> 2) << 5) | ((((c >> 5) & 31) >> 2) << 2) | ((c >> 10) >> 3);
          if (q > 254) q = 254;
          idx = (u8)(q + 1);
        }
        packed |= (u16)idx << (k * 8);
      }
      int px = x + 64, py = y + 64;
      int tile = (py >> 3) * 16 + (px >> 3);
      int off = tile * 64 + (py & 7) * 8 + (px & 7);
      dst[off >> 1] = packed;
    }
  }
  cd_sprite_ready = 1;
}

static void cd_sprite_hide(void) {
  cd_sprite_visible = 0;
  cd_sprite_dirty = 1;
}

static void cd_sprite_show(int cx, int cy, int r) {
  if (!opt_art || !cover_loaded) { cd_sprite_hide(); return; }
  int want_r = ui_theme ? 46 : 40;
  if (!cd_sprite_ready || cd_sprite_art_r != want_r) cd_sprite_build(want_r);
  if (!cd_sprite_ready) { cd_sprite_hide(); return; }
  cd_sprite_cx = (s16)cx;
  cd_sprite_cy = (s16)cy;
  cd_sprite_r = (s16)r;
  cd_sprite_visible = 1;
  cd_sprite_dirty = 1;
}

static void cd_sprite_latch(void) {
  if (!cd_sprite_dirty) return;
  cd_sprite_dirty = 0;
  if (!cd_sprite_visible || !cd_sprite_ready || !opt_art || screen_off) {
    OAM[0] = 200;
    OAM[1] = 0;
    OAM[2] = 512;
    return;
  }
  int co = icos(cd_angle >> 3), si = isin(cd_angle >> 3);
  OAM[0] = (u16)((cd_sprite_cy - 64) & 0xFF) | 0x0100 | 0x0200 | 0x2000;
  OAM[1] = (u16)((cd_sprite_cx - 64) & 0x1FF) | (3 << 14);
  OAM[2] = 512;
  OAM_AFF_PA = (s16)(co >> 6);
  OAM_AFF_PB = (s16)(si >> 6);
  OAM_AFF_PC = (s16)(-si >> 6);
  OAM_AFF_PD = (s16)(co >> 6);
}

static void oam_init(void) {
  for (int i = 0; i < 128; i++) {
    OAM[i * 4 + 0] = 200;
    OAM[i * 4 + 1] = 0;
    OAM[i * 4 + 2] = 0;
    OAM[i * 4 + 3] = 0;
  }
  cd_sprite_ready = 0;
  cd_sprite_visible = 0;
  cd_sprite_dirty = 0;
}


static void draw_screw(int x, int y) {
  draw_circle(x, y, 3, C_BODY_LO);
  draw_circle(x, y, 2, C_BODY_HI);
  fill_rect(x - 2, y, 5, 1, C_EDGE);
  fill_rect(x, y - 2, 1, 5, C_EDGE);
}

static void draw_text_2x(int x, int y, const char *s, u16 c) {
  while (*s) {
    unsigned char ch = (unsigned char)*s++;
    if (ch < 32 || ch > 126) ch = '?';
    const unsigned char *g = font8[ch - 32];
    for (int row = 0; row < 8; row++) {
      unsigned char bits = g[row];
      for (int col = 0; col < 8; col++) if (bits & (0x80 >> col)) {
        fill_rect(x + col * 2, y + row * 2, 2, 2, c);
      }
    }
    x += 16;
  }
}

static void draw_digits_scaled(int x, int y, u32 sec, u16 c, int scale) {
  int m = (int)(sec / 60), ss = (int)(sec % 60);
  int d[4];
  d[0] = (m / 10) % 10; d[1] = m % 10; d[2] = (ss / 10) % 10; d[3] = ss % 10;
  for (int i = 0; i < 4; i++) {
    int gx = x + i * 8 * scale + (i >= 2 ? 8 * scale : 0);
    const unsigned char *g = font8[16 + d[i]];
    for (int row = 0; row < 8; row++) {
      unsigned char bits = g[row];
      for (int col = 0; col < 8; col++) if (bits & (0x80 >> col))
        fill_rect(gx + col * scale, y + row * scale, scale, scale, c);
    }
  }
  int cx = x + 16 * scale;
  fill_rect(cx, y + 2 * scale, scale, scale, c);
  fill_rect(cx, y + 5 * scale, scale, scale, c);
}

static void seg_h(int x, int y, int w, int h, u16 c) { fill_rect(x, y, w, h, c); }
static void draw_seg_digit(int x, int y, int d, int s, u16 c) {
  static const u8 map[10] = {
    0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F
  };
  u8 m = map[d % 10];
  if (m & 0x01) seg_h(x + s, y, 3 * s, s, c);
  if (m & 0x02) seg_h(x + 4 * s, y + s, s, 3 * s, c);
  if (m & 0x04) seg_h(x + 4 * s, y + 5 * s, s, 3 * s, c);
  if (m & 0x08) seg_h(x + s, y + 8 * s, 3 * s, s, c);
  if (m & 0x10) seg_h(x, y + 5 * s, s, 3 * s, c);
  if (m & 0x20) seg_h(x, y + s, s, 3 * s, c);
  if (m & 0x40) seg_h(x + s, y + 4 * s, 3 * s, s, c);
}
static void draw_seg_time(int x, int y, u32 sec, int s, u16 c) {
  int m = (int)(sec / 60), ss = (int)(sec % 60);
  int d[4] = { (m / 10) % 10, m % 10, (ss / 10) % 10, ss % 10 };
  int adv = 6 * s;
  draw_seg_digit(x, y, d[0], s, c);
  draw_seg_digit(x + adv, y, d[1], s, c);
  fill_rect(x + 12 * s, y + 2 * s, s, s, c);
  fill_rect(x + 12 * s, y + 6 * s, s, s, c);
  draw_seg_digit(x + 15 * s, y, d[2], s, c);
  draw_seg_digit(x + 21 * s, y, d[3], s, c);
}

/* Repaint every segment either foreground or background.  A ticking clock
   can then update in place without clearing a 240 px band, which was the
   visible blink on lyrics / CD / spectrum pages. */
static void draw_seg_digit_bg(int x, int y, int d, int s, u16 c, u16 bg) {
  static const u8 map[10] = {
    0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F
  };
  u8 m = map[d % 10];
  seg_h(x + s, y, 3 * s, s, (m & 0x01) ? c : bg);
  seg_h(x + 4 * s, y + s, s, 3 * s, (m & 0x02) ? c : bg);
  seg_h(x + 4 * s, y + 5 * s, s, 3 * s, (m & 0x04) ? c : bg);
  seg_h(x + s, y + 8 * s, 3 * s, s, (m & 0x08) ? c : bg);
  seg_h(x, y + 5 * s, s, 3 * s, (m & 0x10) ? c : bg);
  seg_h(x, y + s, s, 3 * s, (m & 0x20) ? c : bg);
  seg_h(x + s, y + 4 * s, 3 * s, s, (m & 0x40) ? c : bg);
}
static void draw_seg_time_bg(int x, int y, u32 sec, int s, u16 c, u16 bg) {
  int m = (int)(sec / 60), ss = (int)(sec % 60);
  int d[4] = { (m / 10) % 10, m % 10, (ss / 10) % 10, ss % 10 };
  int adv = 6 * s;
  draw_seg_digit_bg(x, y, d[0], s, c, bg);
  draw_seg_digit_bg(x + adv, y, d[1], s, c, bg);
  fill_rect(x + 12 * s, y + 2 * s, s, s, c);
  fill_rect(x + 12 * s, y + 6 * s, s, s, c);
  draw_seg_digit_bg(x + 15 * s, y, d[2], s, c, bg);
  draw_seg_digit_bg(x + 21 * s, y, d[3], s, c, bg);
}

static void draw_hints(void) {
  if (!opt_hints) return;
  draw_utf8(4, 145, "SEL切换 L/R选歌 A暂停 START+L息屏", C_DIM, 236);
}

static void draw_time_line(int x, int y) {
  draw_seg_time_bg(x, y, current_samples() / (wav.rate ? wav.rate : 1), 1, C_FG, C_BG);
  draw_text(x + 28, y, "/", C_DIM);
  draw_seg_time_bg(x + 36, y, wav.samples / (wav.rate ? wav.rate : 1), 1, C_DIM, C_BG);
}

static void draw_time_only(int x, int y) {
  draw_seg_time_bg(x, y, current_samples() / (wav.rate ? wav.rate : 1), 1, C_FG, C_LCD_BG);
}

/* Same digits as draw_time_only but on the cover info panel: the LCD helper
   paints its cells with the LCD dark green, which showed up as dark blocks
   around the digits on a panel of a different colour. */
static void draw_time_panel(int x, int y) {
  draw_seg_time_bg(x, y, current_samples() / (wav.rate ? wav.rate : 1), 1, C_FG, C_PANEL);
}

static void draw_time_dark(int x, int y) {
  draw_seg_time_bg(x, y, current_samples() / (wav.rate ? wav.rate : 1), 2, 0x2104, 0xFFDE);
  draw_text(x + 56, y, "/", 0x4210);
  draw_seg_time_bg(x + 64, y, wav.samples / (wav.rate ? wav.rate : 1), 2, 0x4210, 0xFFDE);
}

static void draw_progress_dark(int x, int y, int w) {
  u32 pos = current_samples();
  u32 total = wav.samples ? wav.samples : 1;
  u32 fill = (u32)((u64)(u32)w * pos / total);  /* v0.7.2 长歌防溢出 */
  if (fill > (u32)w) fill = w;
  if (fill < (u32)w) fill_rect(x + (int)fill, y, w - (int)fill, 3, 0xD6B5);
  if (fill) fill_rect(x, y, (int)fill, 3, 0x0010);
}

static void draw_time_compact(int x, int y) {
  draw_seg_time_bg(x, y, current_samples() / (wav.rate ? wav.rate : 1), 1, C_FG, C_LCD_BG);
  draw_seg_time(x + 30, y, wav.samples / (wav.rate ? wav.rate : 1), 1, C_DIM);
}

static void draw_progress(int x, int y, int w) {
  u32 pos = current_samples();
  u32 total = wav.samples ? wav.samples : 1;
  u32 fill = (u32)((u64)(u32)w * pos / total);  /* v0.7.2 长歌防溢出 */
  if (fill > (u32)w) fill = w;
  /* Repaint only the tail and the filled part.  The bar never goes blank,
     so updating it every frame does not flash. */
  if (fill < (u32)w) fill_rect(x + (int)fill, y, w - (int)fill, 4, C_PANEL);
  if (fill) fill_rect(x, y, (int)fill, 4, ui_theme == 0 ? C_ACC2 : C_ACC);
  if (ui_theme != 0 && fill > 2) fill_rect(x + (int)fill - 2, y - 1, 2, 6, C_ACC2);
}

/* 播放 / 暂停 / 结束 are all two glyphs wide, but their strokes differ, so the
   cell has to be cleared first.  Without this the previous word's pixels stay
   behind and the two words visibly overlap.
   v0.6.23: 标签没变就不重画。旧版封面页动态刷新每 8 帧先擦后画一遍
   「正在播放/播放」，且不在消隐期执行，扫描线扫过擦除中间态时真机上
   「播放」二字不停闪烁。force=1 用于整页重绘（面板刚被刷掉，必须画）。 */
static int label_state(void) { return audio_done ? 2 : (audio_paused ? 1 : 0); }
static signed char status_drawn_state = -1;
static s16 status_drawn_x = -1, status_drawn_y = -1;
static void draw_status(int x, int y, u16 bg, int force) {
  int st = label_state();
  if (!force && st == status_drawn_state && x == status_drawn_x && y == status_drawn_y)
    return;
  const char *s = audio_paused ? "暂停" : (audio_done ? "结束" : "播放");
  fill_rect(x - 1, y - 2, 28, 14, bg);
  if (ui_theme == 0) draw_utf8(x, y, s, audio_paused ? C_ACC2 : C_LCD, 230);
  else draw_utf8(x, y, s, audio_paused ? C_ACC2 : C_ACC, 230);
  status_drawn_state = (signed char)st;
  status_drawn_x = (s16)x;
  status_drawn_y = (s16)y;
}

/* The panel label follows the state as well: a paused track that still says
   正在播放 is just wrong, and the two labels have different widths, so the
   cell is cleared before every repaint. */
static const char *cover_state_label(void) {
  if (audio_done) return "播放结束";
  return audio_paused ? "已暂停" : "正在播放";
}

static signed char cover_state_drawn = -1;
static void draw_cover_state(int x, int y, u16 bg, int force) {
  int st = label_state();
  if (!force && st == cover_state_drawn) return;
  fill_rect(x - 1, y - 2, 58, 14, bg);
  draw_utf8(x, y, cover_state_label(), C_ACC2, 230);
  cover_state_drawn = (signed char)st;
}

static void draw_track_no(int x, int y) {
  draw_utf8(x, y, "曲目 01", ui_theme ? C_DIM : C_LCD, 230);
}

/* ---- album art mapped full-bleed onto a rotating CD label ---- */
static void draw_cover_circle_rot(int cx, int cy, int r, int hole, int angle) {
  int h2 = hole * hole, r2 = r * r;
  int k = (COVER_W / 2) * 16384 / r;
  int co = icos_f(angle), si = isin_f(angle);
  int a = (co * k) >> 14;
  int b = (si * k) >> 14;
  const u16 *src = cover_buf;
  /* Incremental rotation: no per-pixel multiplies and no putpix() calls.
     The disc lies fully inside the 240x160 framebuffer. */
  for (int dy = -r; dy <= r; dy++) {
    int bx = -dy * b;
    int by = dy * a;
    int d2 = dy * dy + r * r;
    int rx = bx - r * a;
    int ry = by - r * b;
    volatile u16 *dst = VRAM + (cy + dy) * 240 + cx - r;
    for (int dx = -r; dx <= r; dx++, d2 += (dx << 1) + 1, rx += a, ry += b) {
      if (d2 > r2 || d2 < h2) continue;
      int sx = (rx >> 14) + COVER_W / 2;
      int sy = (ry >> 14) + COVER_H / 2;
      if (sx < 0) sx = 0; else if (sx >= COVER_W) sx = COVER_W - 1;
      if (sy < 0) sy = 0; else if (sy >= COVER_H) sy = COVER_H - 1;
      dst[dx + r] = cover_loaded ? src[sy * COVER_W + sx] : (u16)0x318C;
    }
  }
}

static void draw_cd_label_rings(int cx, int cy, int r) {
  if (ui_theme == 0) {
    draw_circle_outline(cx, cy, r, C_BODY_HI);
    draw_circle_outline(cx, cy, r - 1, 0x5294);
    draw_circle(cx, cy, 8, C_BODY_LO);
    draw_circle(cx, cy, 4, C_BG);
    draw_circle_outline(cx, cy, 8, C_FG);
  } else {
    draw_circle_outline(cx, cy, r, C_ACC);
    draw_circle_outline(cx, cy, r - 1, 0x0861);
    draw_circle(cx, cy, 8, 0x0861);
    draw_circle(cx, cy, 4, C_BG);
    draw_circle_outline(cx, cy, 8, C_ACC2);
  }
}

static void draw_cd_label(int cx, int cy, int r) {
  draw_cover_circle_rot(cx, cy, r, 8, cd_angle);
  draw_cd_label_rings(cx, cy, r);
}

/* Build the next rotated CD frame off-screen.  The visible framebuffer is
   never touched here, so a slow 14k-pixel rotation cannot tear the page. */
static void cd_half_build(int r) {
  int r2 = r * r, r1 = r - 1, r12 = r1 * r1;
  for (int dy = -r; dy <= r; dy++) {
    cd_half_tab[dy + r] = (s16)isqrt32(r2 - dy * dy);
    cd_half2_tab[dy + r] = (s16)((dy > -r1 && dy < r1) ? isqrt32(r12 - dy * dy) : 0);
  }
  cd_half_r = r;
}

HOT_IWRAM static void cd_rot_build(int cx, int cy, int r, int hole, int angle) {
  int w = CD_ROT_STRIDE(r);
  if (cd_half_r != r) cd_half_build(r);
  if (cd_hole_h != hole || cd_hole_r != r) {  /* v0.7.2 表按 dy+r 索引，换主题半径变了必须重建 */
    int h2m = hole * hole - 1;
    for (int dy = -r; dy <= r; dy++) {
      int dy2 = dy * dy;
      cd_hole_tab[dy + r] = (dy2 <= h2m) ? (s16)isqrt32((u32)(h2m - dy2)) : (s16)-1;
    }
    cd_hole_h = hole;
    cd_hole_r = r;
  }
  int r2 = r * r;
  int k = (COVER_W / 2) * 16384 / r;
  int co = icos_f(angle), si = isin_f(angle);
  int a = (co * k) >> 14;
  int b = (si * k) >> 14;
  const u16 *src = cover_buf;
  const int has_cover = cover_loaded;
  /* Only pixels inside the disc are stored.  The bezel/background outside
     the circle is never touched, so there is no need to read VRAM here. */
  for (int dy = -r; dy <= r; dy++) {
    /* 只走这一行真正落在圆盘里的跨度：原来扫整个外接正方形，多算 23%
       的像素。中心孔那一小段直接分成左右两段循环跳过，内循环里不再
       做 d2 累加和比较，每像素再省 3 条指令。 */
    int half = cd_half_tab[dy + r];
    int hh = cd_hole_tab[dy + r];
    u16 *drow = cd_rot_buf + (dy + r) * w;
    for (int pass = 0; pass < 2; pass++) {
      int dxa, dxb;
      if (pass == 0) { dxa = -half; dxb = (hh < 0) ? half : (-hh - 1); }
      else { if (hh < 0) break; dxa = hh + 1; dxb = half; }
      if (dxa > dxb) continue;
      int rx = dxa * a - dy * b;
      int ry = dy * a + dxa * b;
      u16 *out = drow + dxa + r;
      int n = dxb - dxa + 1;
      /* 两像素一轮展开：像素映射公式与原来逐像素完全一致，只省循环开销。 */
      while (n >= 2) {
        int sx = (rx >> 14) + COVER_W / 2;
        int sy = (ry >> 14) + COVER_H / 2;
        if ((unsigned)sx >= COVER_W) sx = sx < 0 ? 0 : COVER_W - 1;
        if ((unsigned)sy >= COVER_H) sy = sy < 0 ? 0 : COVER_H - 1;
        out[0] = has_cover ? src[sy * COVER_W + sx] : (u16)0x318C;
        rx += a; ry += b;
        sx = (rx >> 14) + COVER_W / 2;
        sy = (ry >> 14) + COVER_H / 2;
        if ((unsigned)sx >= COVER_W) sx = sx < 0 ? 0 : COVER_W - 1;
        if ((unsigned)sy >= COVER_H) sy = sy < 0 ? 0 : COVER_H - 1;
        out[1] = has_cover ? src[sy * COVER_W + sx] : (u16)0x318C;
        rx += a; ry += b; out += 2; n -= 2;
      }
      if (n) {
        int sx = (rx >> 14) + COVER_W / 2;
        int sy = (ry >> 14) + COVER_H / 2;
        if ((unsigned)sx >= COVER_W) sx = sx < 0 ? 0 : COVER_W - 1;
        if ((unsigned)sy >= COVER_H) sy = sy < 0 ? 0 : COVER_H - 1;
        *out = has_cover ? src[sy * COVER_W + sx] : (u16)0x318C;
      }
    }
  }
  /* The hub does not rotate, so it is painted into the same offscreen buffer
     right here.  Doing it here (instead of after the VBlank copy) keeps the
     whole VBlank window down to DMA traffic: the old code drew three filled
     circles from the CPU after the copy, which on real hardware could run
     past the end of VBlank and leave the beam showing a half updated disc -
     read on screen as the platter flickering and jumping around. */
  {
    int c = r;
    u16 ring = (ui_theme == 0) ? C_BODY_HI : C_ACC;
    u16 hub  = (ui_theme == 0) ? C_BODY_LO : 0x0861;
    u16 edge = (ui_theme == 0) ? C_FG : C_ACC2;
    for (int dy = -9; dy <= 9; dy++) {
      for (int dx = -9; dx <= 9; dx++) {
        int d2 = dx * dx + dy * dy;
        if (d2 > 81) continue;
        u16 col;
        if (d2 <= 16) col = C_BG;        /* spindle hole */
        else if (d2 >= 56) col = edge;   /* outline ring at r=8 */
        else col = hub;                  /* dark hub */
        cd_rot_buf[(dy + c) * w + (dx + c)] = col;
      }
    }
  }
  /* The two outline rings belong to the disc, so they have to travel with it.
     The old code drew them once when the page was painted; the first rotated
     frame then erased them, leaving a ragged dark rim around the platter
     (read on hardware as a black edge and a broken outline). */
  {
    int W = CD_ROT_STRIDE(r);
    u16 hi = (ui_theme == 0) ? C_BODY_HI : C_ACC;
    u16 lo = (ui_theme == 0) ? 0x5294 : 0x0861;
    int r1 = r - 1;
    for (int dy = -r; dy <= r; dy++) {
      int i = dy + r;
      int ww = cd_half_tab[i];
      if (r - ww >= 0) cd_rot_buf[i * W + (r - ww)] = hi;
      if (r + ww < W) cd_rot_buf[i * W + (r + ww)] = hi;
      /* Second pixel inward as well: next to the poles the span is only a few
         pixels wide and a single-pixel ring leaves a black hairline on the
         inside of the rim. */
      if (ww >= 1) {
        if (r - ww + 1 >= 0) cd_rot_buf[i * W + (r - ww + 1)] = hi;
        if (r + ww - 1 < W) cd_rot_buf[i * W + (r + ww - 1)] = hi;
      }
      if (dy > -r1 && dy < r1) {
        int w2 = cd_half2_tab[i];
        if (w2 != ww) {
          if (r - w2 >= 0) cd_rot_buf[i * W + (r - w2)] = lo;
          if (r + w2 < W) cd_rot_buf[i * W + (r + w2)] = lo;
        }
      }
    }
  }
  cd_rot_cx = (s16)cx; cd_rot_cy = (s16)cy; cd_rot_r = (s16)r;
  cd_rot_pending = 1;
}

HOT_IWRAM static void cd_rot_present(void) {
  if (!cd_rot_pending) return;
  int cx = cd_rot_cx, cy = cd_rot_cy, r = cd_rot_r, w = CD_ROT_STRIDE(r);
  volatile u16 *fb = VRAM;
  /* Copy only the pixels inside the circle, one DMA per scanline.  A full
     rectangle CPU copy outlasts VBlank on real hardware and leaves the lower
     half of the disc showing the previous frame. */
  if (cd_half_r != r) cd_half_build(r);
  for (int dy = -r; dy <= r; dy++) {
    int half = cd_half_tab[dy + r];
    int span = half * 2 + 1;
    u16 *srow = cd_rot_buf + (dy + r) * w + (r - half);
    volatile u16 *drow = fb + (cy + dy) * 240 + (cx - half);
    REG_DMA3CNT = 0;
    REG_DMA3SAD = (u32)srow;
    REG_DMA3DAD = (u32)drow;
    REG_DMA3CNT = (u32)span | 0x80000000u;
    while (REG_DMA3CNT & 0x80000000u) { }
  }
  cd_rot_pending = 0;
}
static void draw_cd_disc(int cx, int cy, int r) {
  draw_circle(cx, cy, r + 3, C_EDGE);
  draw_circle(cx, cy, r + 1, 0x2104);
  draw_cd_label(cx, cy, r);
}

static u32 g_frame_no;
static void draw_title_scroll(int x, int y, int w, int h, u16 fg, u16 bg, u32 tick) {
  (void)tick;
  fill_rect(x, y - 2, w, h, bg);
  int n = (int)strlen(song_title);
  const char *cut = strstr(song_title, " - ");
  if (w <= 80 && cut) n = (int)(cut - song_title);
  draw_utf8_clip_n(x, y, song_title, n, fg, x, x + w);
}

/* Both skins are compiled into the same ROM.  These temporary names keep
   the two sets of view functions apart; dispatchers are added afterwards. */
#define draw_cover_view        retro_draw_cover_view
#define draw_lyrics_lines      retro_draw_lyrics_lines
#define draw_lyrics_view       retro_draw_lyrics_view
#define draw_spec_bars         retro_draw_spec_bars
#define draw_spec_view         retro_draw_spec_view
#define draw_cd_time_dynamic   retro_draw_cd_time_dynamic
#define draw_cd_spin           retro_draw_cd_spin
#define draw_cd_dynamic        retro_draw_cd_dynamic
#define draw_cd_view           retro_draw_cd_view

/* ================= RETRO ================= */
static void retro_bg(void) {
  vgrad(0, 0, 240, 160, 0x18E3, 0x0841);
  for (int i = -160; i < 240; i += 28) draw_line(i, 0, i + 70, 160, 0x2104);
  fill_rect(0, 0, 240, 2, 0x0000);
}

static void retro_body(void) {
  fill_round_rect(11, 27, 224, 124, 11, 0x0000);
  fill_round_rect(8, 24, 224, 124, 11, C_EDGE);
  fill_round_rect(10, 26, 220, 120, 9, C_BODY);
  vgrad(12, 29, 216, 114, C_BODY_HI, C_BODY_LO);
  fill_round_rect(10, 26, 220, 3, 2, 0x739C);
  fill_rect(12, 143, 216, 2, 0x4210);
  draw_screw(17, 34); draw_screw(223, 34);
  draw_screw(17, 138); draw_screw(223, 138);
  draw_text(22, 29, "SUPERFW", C_EDGE);
  /* 这个装饰标签原来画在 x=198：右边被屏幕边缘切掉，下面三行又被后面画的
     LCD 面板盖住，只剩下半截字。挪到 #SUPERFW 右边、LCD 左边的空档里。 */
  draw_utf8(90, 29, "CD-01", C_EDGE, 128);

}

static void retro_lcd_static(void) {
  fill_round_rect(130, 34, 96, 64, 3, C_EDGE);
  fill_rect(132, 36, 92, 60, 0x0000);
  fill_rect(133, 37, 90, 58, C_LCD_BG);
  /* scanlines first, text on top so glyphs stay clean */
  for (int y = 40; y < 94; y += 4) fill_rect(133, y, 90, 1, 0x0180);
  draw_utf8(136, 41, "曲目 01", C_LCD, 220);
  draw_status(196, 41, C_LCD_BG, 1);
}

static void retro_lcd_time_only(void) {
  /* status stays in the header */
  fill_rect(194, 39, 28, 14, C_LCD_BG);
  draw_status(196, 41, C_LCD_BG, 1);
  /* separator, then the big time on its own line */
  fill_rect(134, 71, 88, 24, C_LCD_BG);
  fill_rect(136, 70, 52, 1, 0x0180);
  draw_seg_time(152, 73, current_samples() / (wav.rate ? wav.rate : 1), 2, C_LCD);
}

static void retro_lcd_text(void) {
  /* singer line */
  fill_rect(134, 54, 88, 16, C_LCD_BG);
  draw_utf8(136, 57, "歌手", C_LCD_DIM, 220);
  draw_title_scroll(164, 57, 56, 14, C_LCD, C_LCD_BG, 0);
  retro_lcd_time_only();
}

static void draw_retro_buttons(void) {
  const char *labels[4] = {"上一曲", "播放", "下一曲", "停止"};
  for (int i = 0; i < 4; i++) {
    int x = 22 + i * 47;
    int tw = text_width_utf8(labels[i], 39);
    int tx = x + (41 - tw) / 2;
    fill_round_rect(x + 1, 127, 41, 16, 4, 0x0000);
    fill_round_rect(x, 125, 41, 16, 4, 0x294A);
    fill_round_rect(x + 1, 126, 39, 12, 3, 0x6B5A);
    fill_rect(x + 3, 127, 35, 1, 0x739C);
    draw_utf8(tx, 126, labels[i], C_EDGE, x + 41);
  }
}

static void retro_player_static(void) {
  retro_bg();
  retro_body();
  retro_lcd_static();
  retro_lcd_text();
  draw_progress(134, 102, 84);
  draw_retro_buttons();
}

static void draw_cover_view(void) {
  retro_bg();
  if (!opt_art) {
    draw_utf8_center(70, "请开启封面", C_ACC2);
    draw_hints();
    return;
  }
  /* jewel case shadow */
  fill_round_rect(18, 17, 146, 132, 4, 0x0000);
  fill_round_rect(16, 13, 146, 132, 4, C_BODY_LO);
  fill_round_rect(18, 15, 142, 128, 3, 0x739C);
  draw_cover(24, 19, 108, 108);
  /* plastic rim, spine and disc logo */
  fill_rect(18, 15, 3, 128, 0x7FFF);
  fill_rect(148, 15, 12, 128, 0x5AD6);
  fill_rect(150, 17, 2, 124, 0x739C);
  draw_text(153, 20, "C", C_EDGE); draw_text(153, 28, "D", C_EDGE);
  /* info panel */
  fill_round_rect(164, 14, 68, 130, 4, 0x0000);
  fill_rect(165, 15, 66, 128, C_PANEL);
  fill_rect(165, 15, 66, 2, C_ACC2);
  draw_cover_state(168, 20, C_PANEL, 1);
  draw_title_scroll(168, 37, 62, 28, C_FG, C_PANEL, 0);
  draw_time_panel(168, 84);
  draw_text(168, 94, "/", C_DIM);
  draw_seg_time(176, 94, wav.samples / (wav.rate ? wav.rate : 1), 1, C_DIM);
  draw_status(168, 106, C_PANEL, 1);
  draw_progress(168, 120, 58);
  draw_hints();
}

static void draw_lyrics_lines(void);
static void draw_lyrics_view(void) {
  retro_bg();
  fill_round_rect(17, 15, 208, 136, 3, 0x0000);
  fill_rect(14, 12, 208, 136, 0xFFDE);
  fill_rect(14, 12, 6, 136, 0x0010);
  fill_rect(20, 12, 1, 136, 0xD6B5);
  draw_utf8(28, 17, song_title, 0x2104, 218);
  fill_rect(28, 32, 186, 1, 0x5AD6);
  draw_lyrics_lines();
  draw_time_dark(28, 122);
  draw_progress_dark(100, 143, 108);
  draw_hints();
}

static void draw_lyrics_lines(void) {
  u32 ms = samples_ms(current_samples());  /* v0.7.2 防乘法溢出 */
  int cur = lrc_loaded ? lrc_current(ms) : -1;
  int first = lyric_page_start(cur);
  g_lyric_page = first;
  g_lyric_cur = cur;
  fill_rect(24, 36, 190, 96, 0xFFDE);
  if (!opt_lyrics) {
    int w = text_width_utf8("请开启歌词", 186);
    draw_utf8(26 + (190 - w) / 2, 70, "请开启歌词", 0x4208, 218);
    return;
  }
  if (!lrc_loaded || lrc_n == 0) {
    int w = text_width_utf8("无歌词", 186);
    draw_utf8(26 + (190 - w) / 2, 70, "无歌词", 0x4208, 218);
    return;
  }
  for (int i = 0; i < 5; i++) {
    int idx = first + i;
    if (idx >= lrc_n) break;
    const char *line = lrc_buf + lrc_lines[idx].off;
    int w = text_width_utf8(line, 186);
    int x = 26 + (186 - w) / 2;
    u16 col = (idx == cur) ? 0x0010 : 0x4210;
    draw_utf8(x, 38 + i * 16, line, col, 218);
  }
}
static void retro_lyric_row_swap(int old_cur, int new_cur, int first) {
  for (int i = 0; i < 5; i++) {
    int idx = first + i;
    if ((idx != old_cur && idx != new_cur) || idx >= lrc_n) continue;
    const char *line = lrc_buf + lrc_lines[idx].off;
    int w = text_width_utf8(line, 186);
    int x = 26 + (186 - w) / 2;
    int y = 38 + i * 16;
    fill_rect(24, y - 2, 190, 16, 0xFFDE);
    draw_utf8(x, y, line, idx == new_cur ? 0x0010 : 0x4210, 218);
  }
}

static void draw_spec_bars(void);
static void draw_spec_view(void) {
  retro_bg();
  retro_body();
  /* disc smaller */
  draw_cd_disc(68, 80, 38);
  fill_round_rect(128, 34, 98, 82, 3, C_EDGE);
  fill_rect(130, 36, 94, 78, 0x0000);
  fill_rect(131, 37, 92, 76, C_LCD_BG);
  draw_utf8(134, 39, "频谱", C_LCD, 220);
  draw_time_only(190, 41);
  fill_rect(132, 51, 90, 49, C_LCD_BG);
  for (int i = 0; i < 12; i++) spec_drawn[i] = 0;
  draw_spec_bars();
  draw_progress(134, 106, 88);
  draw_retro_buttons();
  draw_hints();
}

static void draw_spec_bars(void) {
  for (int i = 0; i < 12; i++) {
    int x = 134 + i * 7;
    int h = spec[i] * 38 / 100;
    if (h < 2) h = 2;
    int old = spec_drawn[i];
    if (old == h) continue;
    /* Clear the whole union of old/new bar area.  Clearing only the shrink
       gap left the previous white cap inside the new bar as a white stripe. */
    int ymax = (old > h) ? old : h;
    fill_rect(x, 99 - ymax, 4, ymax, C_LCD_BG);
    for (int y = 0; y < h; y += 3) {
      int seg = (y + 2 <= h) ? 2 : h - y;
      fill_rect(x, 99 - y, 4, seg, C_LCD);
    }
    int cap = (h < 4) ? h : 3;
    fill_rect(x, 99 - h, 4, cap, C_FG);
    spec_drawn[i] = h;
  }
}

static void draw_cd_time_dynamic(void) {
  if (!opt_art) return;
  /* IE 不再屏蔽：这一小段绘制恰好跨过 bank 边界时，中断会被推迟到主循环里补，
     DMA 于是把上一块 PCM 再放一遍（撕拉 + 回退）。中断处理只改 DMA1/定时器，
     和绘制的 DMA3 不冲突，可以直接让它打断绘制。 */
  draw_seg_time_bg(152, 73, current_samples() / (wav.rate ? wav.rate : 1), 2, C_LCD, C_LCD_BG);
  draw_progress(134, 102, 84);
}

static void draw_cd_spin(void) {
  if (!opt_art || !cover_loaded) return;
  cd_rot_build(74, 82, 42, 8, cd_angle);
}

static void draw_cd_dynamic(void) {
  draw_cd_time_dynamic();
}

static void draw_cd_view(void) {
  retro_bg();
  if (!opt_art) {
    draw_utf8_center(70, "请开启封面", C_ACC2);
    draw_hints();
    return;
  }
  retro_player_static();
  draw_cd_disc(74, 82, 42);
  if (!cover_loaded) {
    int w = text_width_utf8("无封面", 108);
    fill_round_rect(74 - w / 2 - 6, 100, w + 12, 16, 2, 0x0000);
    draw_utf8(74 - w / 2, 102, "无封面", C_FG, 120);
  }
  draw_hints();
}

#undef draw_cover_view
#undef draw_lyrics_lines
#undef draw_lyrics_view
#undef draw_spec_bars
#undef draw_spec_view
#undef draw_cd_time_dynamic
#undef draw_cd_spin
#undef draw_cd_dynamic
#undef draw_cd_view

#define draw_cover_view        modern_draw_cover_view
#define draw_lyrics_lines      modern_draw_lyrics_lines
#define draw_lyrics_view       modern_draw_lyrics_view
#define draw_spec_bars         modern_draw_spec_bars
#define draw_spec_view         modern_draw_spec_view
#define draw_cd_time_dynamic   modern_draw_cd_time_dynamic
#define draw_cd_spin           modern_draw_cd_spin
#define draw_cd_dynamic        modern_draw_cd_dynamic
#define draw_cd_view           modern_draw_cd_view

/* ================= MODERN ================= */
static void modern_bg(void) {
  vgrad(0, 0, 240, 160, 0x0841, 0x0000);
  draw_circle(208, 20, 62, 0x0861);
  draw_circle(208, 20, 52, 0x10A2);
  draw_circle(24, 138, 58, 0x0841);
  for (int y = 24; y < 160; y += 24) fill_rect(0, y, 240, 1, 0x10A2);
  fill_rect(0, 0, 240, 2, C_ACC);
  fill_rect(0, 158, 240, 2, C_ACC2);
}

static void modern_header(void) {
  draw_text(8, 5, "SUPERFW", C_ACC);
}

static void draw_cover_view(void) {
  modern_bg();
  modern_header();
  if (!opt_art) {
    draw_utf8_center(70, "请开启封面", C_ACC2);
    return;
  }
  fill_round_rect(61, 6, 122, 122, 6, 0x0000);
  fill_rect(60, 5, 120, 120, C_EDGE);
  draw_cover(62, 7, 116, 116);

  draw_utf8_center(126, song_title, C_FG);
  draw_time_line(92, 143);
  draw_progress(20, 154, 200);
}

static void draw_lyrics_lines(void);
static void draw_lyrics_view(void) {
  modern_bg();
  modern_header();
  draw_utf8(10, 22, "歌词", C_ACC, 236);
  draw_utf8(48, 22, song_title, C_DIM, 232);
  draw_lyrics_lines();
  draw_time_line(12, 141);
  draw_progress(80, 154, 148);
}

static void draw_lyrics_lines(void) {
  u32 ms = samples_ms(current_samples());  /* v0.7.2 防乘法溢出 */
  int cur = lrc_loaded ? lrc_current(ms) : -1;
  int first = lyric_page_start(cur);
  g_lyric_page = first;
  g_lyric_cur = cur;
  fill_rect(0, 36, 240, 106, 0x0000);
  if (!opt_lyrics) {
    draw_utf8_center(70, "请开启歌词", C_DIM);
    return;
  }
  if (!lrc_loaded || lrc_n == 0) {
    draw_utf8_center(70, "无歌词", C_ACC);
    return;
  }
  for (int i = 0; i < 5; i++) {
    int idx = first + i;
    if (idx >= lrc_n) break;
    const char *line = lrc_buf + lrc_lines[idx].off;
    int w = text_width_utf8(line, 224);
    int x = (240 - w) / 2;
    u16 col = (idx == cur) ? C_FG : C_DIM;
    if (idx == cur) {
      fill_round_rect(x - 4, 38 + i * 20, w + 8, 18, 3, 0x10A2);
      fill_rect(x - 4, 38 + i * 20, 2, 18, C_ACC);
    }
    draw_utf8(x, 41 + i * 20, line, col, 238);
  }
}
static void modern_lyric_row_swap(int old_cur, int new_cur, int first) {
  for (int i = 0; i < 5; i++) {
    int idx = first + i;
    if ((idx != old_cur && idx != new_cur) || idx >= lrc_n) continue;
    const char *line = lrc_buf + lrc_lines[idx].off;
    int w = text_width_utf8(line, 224);
    int x = (240 - w) / 2;
    int y = 38 + i * 20;
    if (idx == old_cur) {
      fill_rect(x - 4, y, w + 8, 18, 0x0000);
      draw_utf8(x, y + 3, line, C_DIM, 238);
    }
    if (idx == new_cur) {
      fill_round_rect(x - 4, y, w + 8, 18, 3, 0x10A2);
      fill_rect(x - 4, y, 2, 18, C_ACC);
      draw_utf8(x, y + 3, line, C_FG, 238);
    }
  }
}

static void draw_spec_bars(void);
static void draw_spec_view(void) {
  modern_bg();
  modern_header();
  draw_utf8(8, 18, song_title, C_FG, 232);
  draw_time_line(8, 40);
  fill_rect(8, 52, 224, 80, 0x0000);
  for (int i = 0; i < 12; i++) spec_drawn[i] = 0;
  draw_spec_bars();
  draw_progress(8, 152, 224);
}

static void draw_spec_bars(void) {
  for (int i = 0; i < 12; i++) {
    int x = 10 + i * 18;
    int h = spec[i] * 78 / 100;
    if (h < 2) h = 2;
    int old = spec_drawn[i];
    if (old == h) continue;
    /* Clear union of old/new bar area so the old white cap cannot remain
       as a white stripe between cells. */
    int ymax = (old > h) ? old : h;
    fill_rect(x, 132 - ymax, 12, ymax, 0x0000);
    for (int y = 0; y < h; y += 4) {
      int seg = (y + 3 <= h) ? 3 : h - y;
      fill_rect(x, 132 - y, 12, seg, C_CYAN);
    }
    int cap = (h < 8) ? h : 8;
    fill_rect(x, 132 - h, 12, cap, C_FG);
    if (h > 34) {
      int mh = 8;
      if (cap + mh > h) mh = h - cap;
      if (mh > 0) fill_rect(x, 132 - h + cap, 12, mh, 0x7C1F);
    }
    fill_rect(x, 134, 12, 3, 0x18C3);
    spec_drawn[i] = h;
  }
}

static void draw_cd_time_dynamic(void) {
  if (!opt_art) return;
  draw_time_line(92, 143);
  draw_progress(20, 156, 200);
}

static void draw_cd_spin(void) {
  if (!opt_art || !cover_loaded) return;
  cd_rot_build(120, 68, 48, 8, cd_angle);
}

static void draw_cd_dynamic(void) {
  draw_cd_time_dynamic();
}

static void draw_cd_view(void) {
  modern_bg();
  modern_header();
  if (!opt_art) {
    draw_utf8_center(70, "请开启封面", C_ACC2);
    return;
  }
  draw_cd_disc(120, 68, 48);
  if (!cover_loaded) {
    fill_round_rect(86, 92, 68, 16, 2, 0x0000);
    draw_utf8_center(94, "无封面", C_FG);
  }
  draw_utf8_center(122, song_title, C_FG);
  draw_time_line(92, 143);
  draw_progress(20, 156, 200);
}
#undef draw_cover_view
#undef draw_lyrics_lines
#undef draw_lyrics_view
#undef draw_spec_bars
#undef draw_spec_view
#undef draw_cd_time_dynamic
#undef draw_cd_spin
#undef draw_cd_dynamic
#undef draw_cd_view

/* Runtime skin dispatchers. */
static void draw_cover_view(void)      { if (ui_theme) modern_draw_cover_view(); else retro_draw_cover_view(); }
static void draw_lyrics_view(void)     { if (ui_theme) modern_draw_lyrics_view(); else retro_draw_lyrics_view(); }
static void draw_spec_view(void)       { if (ui_theme) modern_draw_spec_view(); else retro_draw_spec_view(); }
static void draw_cd_view(void)         { if (ui_theme) modern_draw_cd_view(); else retro_draw_cd_view(); }
static void draw_lyrics_lines(void)    { if (ui_theme) modern_draw_lyrics_lines(); else retro_draw_lyrics_lines(); }
static void draw_spec_bars(void)       { if (ui_theme) modern_draw_spec_bars(); else retro_draw_spec_bars(); }
static void draw_cd_time_dynamic(void) { if (ui_theme) modern_draw_cd_time_dynamic(); else retro_draw_cd_time_dynamic(); }
/* The disc angle follows the audio clock instead of the frame counter, so the
   platter always turns at the same angular speed no matter how fast the UI
   runs.  One revolution every CD_SEC_PER_REV seconds, in the same 64 steps
   the sine table uses. */
#define CD_SEC_PER_REV 9
static u16 cd_angle_now(void) {
  u32 rate = wav.rate ? wav.rate : 32000u;
  u32 rev = rate * (u32)CD_SEC_PER_REV;
  u32 pos = current_samples() % rev;
  return (u16)((pos * 512u) / rev);
}

static void draw_cd_spin(void) {
  if (ui_theme) modern_draw_cd_spin(); else retro_draw_cd_spin();
}
HOT_IWRAM static void draw_cd_spin_timed(void) {
  if (!audio_playing || audio_paused) return;
  if (!opt_art || !cover_loaded) return;
  /* 音频绝对优先：缓冲见底（ahead==0，下一块还没填上）时这一步什么都不做。
     v0.6.19 去掉了门限，结果每个旋转帧都在和 refill 抢时间，主循环一帧
     超过 16.7 ms，fill 次数掉下来，DMA 只能重放上一块 = 撕拉声 + 音乐回退。 */
  int ahead = banks_ahead();
  if (ahead < 1) return;
  u16 a = cd_angle_now();
  if (a == cd_angle) return;
  /* 分级降频（间隔单位是主循环轮次）：缓冲富余（>=3 块）时每轮都转，
     2 块时隔一轮，只剩 1 块时仍隔 8 轮——缓冲见底时绝不放松门限，
     v0.6.19 的撕拉/回退就是这么来的，声音永远优先于盘面。
     角度步进已减半到 512 步/圈，同样转速下每步只有原来一半。 */
  u32 gap = (ahead >= 3) ? 1u : (ahead == 2 ? 2u : 8u);
  if (g_frame_no - cd_spin_frame < gap) return;
  cd_spin_frame = g_frame_no;
  cd_angle = a;
  if (ui_theme) cd_rot_build(120, 68, 48, 8, cd_angle);
  else          cd_rot_build(74, 82, 42, 8, cd_angle);
}
static void draw_cd_dynamic(void)      { if (ui_theme) modern_draw_cd_dynamic(); else retro_draw_cd_dynamic(); }

static void draw_header(void) {
  if (ui_theme == 0) {
    fill_rect(0, 0, 240, 12, 0x2104);
    draw_text(2, 0, "SUPERFW MUSIC v0.7.7", C_ACC2);
  } else {
    fill_rect(0, 0, 240, 12, 0x0000);
    draw_text(2, 4, "SUPERFW MUSIC", C_ACC);
  }
}

static void draw_view(void);
static u8 toast_frames;
static void toast_restore(void);

static void redraw_view_synced(void) {
  /* Start a full-page paint at VBlank instead of an arbitrary scanline;
     otherwise the top/bottom of the page visibly tears while it is drawn. */
  wait_vblank();
  /* 整页重绘前先把提示条占的像素还回去，否则它到期时会把旧画面贴到新页面上。 */
  if (toast_frames) toast_restore();
  draw_view();
  g_last_view = view;
}

static void draw_view(void) {
  if (screen_off) return;
  if (view != VIEW_CD || !opt_art) { cd_sprite_hide(); cd_rot_pending = 0; }
  switch (view) {
    case VIEW_COVER: draw_cover_view(); break;
    case VIEW_LYRICS: draw_lyrics_view(); break;
    case VIEW_CD: draw_cd_view(); break;
    default: draw_spec_view(); break;
  }
  g_last_view = view;
}

/* ---- list ---- */
static int has_audio(const char *s) {
  int n = strlen(s);
  if (n < 4) return 0;
  const char *e = s + n - 4;
  int wav = e[0] == '.' && (e[1] == 'w' || e[1] == 'W') &&
            (e[2] == 'a' || e[2] == 'A') && (e[3] == 'v' || e[3] == 'V');
  int mp3 = e[0] == '.' && (e[1] == 'm' || e[1] == 'M') &&
            (e[2] == 'p' || e[2] == 'P') && e[3] == '3';
  return wav || mp3;
}
static int is_mp3(const char *s) {
  int n = strlen(s);
  return n >= 4 && s[n-4] == '.' && (s[n-3] == 'm' || s[n-3] == 'M') &&
         (s[n-2] == 'p' || s[n-2] == 'P') && s[n-1] == '3';
}

/* Pixels under the badge are saved and put back when it expires.  Redrawing a
   whole page just to clear a 96x16 corner is what made the list look like it
   flashed on every key press, so the badge restores itself instead. */
static void toast_restore(void) {
  if (toast_x < 0) { toast_frames = 0; return; }
  for (int yy = 0; yy < TOAST_H; yy++) {
    volatile u16 *dst = VRAM + yy * 240 + toast_x;
    const u16 *src = toast_save + yy * TOAST_MAXW;
    for (int xx = 0; xx < (int)toast_w; xx++) dst[xx] = src[xx];
  }
  toast_x = -1;
  toast_frames = 0;
}

/* Small badge in the empty top-right corner of the header.  Anything drawn
   over the middle of the page collides with the title/time lines, which are
   at different heights on every view. */
static void show_toast(const char *msg) {
  if (toast_frames) toast_restore();
  int w = text_width_utf8(msg, 200);
  int bw = w + 10;
  if (bw > TOAST_MAXW) bw = TOAST_MAXW;
  int bx = 238 - bw;
  if (bx < 96) bx = 96;
  toast_x = (s16)bx;
  toast_w = (u16)bw;
  for (int yy = 0; yy < TOAST_H; yy++) {
    volatile u16 *src = VRAM + yy * 240 + bx;
    u16 *dst = toast_save + yy * TOAST_MAXW;
    for (int xx = 0; xx < bw; xx++) dst[xx] = src[xx];
  }
  fill_rect(bx, 0, bw, TOAST_H, 0x0000);
  fill_rect(bx, 0, bw, 1, C_ACC2);
  fill_rect(bx, TOAST_H - 1, bw, 1, C_ACC2);
  draw_utf8(bx + 5, 1, msg, C_ACC, 238);
  toast_frames = 45;
}

static int save_settings(void);

/* 1 while player_loop() owns the screen, 0 while the song list does. */
static u8 in_player = 0;

/* 返回音乐库时记下"哪一首 + 放到哪儿"，重新进同一首时接着放。
   只记一条：换了歌就重新从头。 */
static int resume_sel = -1;
static u32 resume_pos;

static void toggle_play_mode(void) {
  opt_loop = !opt_loop;
  save_settings();
  show_toast(opt_loop ? "单曲循环" : "顺序播放");
}

static void draw_start_splash(void) {
  cd_sprite_hide();
  clear(C_BG);
  draw_utf8_center(64, "正在播放", C_ACC2);
  draw_utf8_center(84, song_title, C_FG);
}

#define SETTING_ROWS 7
#define SET_ROW_Y0 30
#define SET_ROW_DY 16
static const char *vol_names[3] = {"标准", "加大", "最大"};

static void draw_setting_row(int i, int selected) {
  static const char *labels[SETTING_ROWS] = {"提示栏", "歌词页", "封面/CD", "界面主题", "播放模式", "音量", "音质"};
  int y = SET_ROW_Y0 + i * SET_ROW_DY;
  fill_rect(0, y - 4, 240, 17, C_BG);
  if (selected) {
    fill_round_rect(6, y - 4, 228, 17, 4, C_SEL);
    fill_rect(6, y - 4, 3, 17, C_ACC2);
  }
  draw_utf8(18, y, labels[i], selected ? C_FG : C_DIM, 176);
  const char *v;
  if (i == 5) v = vol_names[vol_level > 2 ? 2 : vol_level];
  else if (i == 6) v = opt_hifi ? "高保真" : "标准";
  else if (i == 3) v = ui_theme ? "现代" : "复古";
  else if (i == 4) v = opt_loop ? "单曲" : "顺序";
  else if (i == 0) v = opt_hints ? "开" : "关";
  else if (i == 1) v = opt_lyrics ? "开" : "关";
  else v = opt_art ? "开" : "关";
  int on = (i == 3 || i == 4 || i == 5) ? 1 :
           (i == 6) ? opt_hifi :
           ((i == 0) ? opt_hints : (i == 1) ? opt_lyrics : opt_art);
  /* 值列左移到 186：三字的“高保真”原来被 230 的右边界切掉最后一个字。 */
  draw_utf8(186, y, v, on ? C_ACC : 0x7BDE, 234);
}

/* 卡写不进时把原因写在右上角，省得用户只看到"保存失败"没法判断 */
static const char *settings_reason(void) {
  switch (settings_err) {
    case FR_WRITE_PROTECTED: return "卡写保护";
    case FR_DENIED:          return "卡已满";
    case FR_NO_PATH:         return "没文件夹";
    case FR_NO_FILE:         return "文件不存在";
    case FR_DISK_ERR:        return "卡写不进";
    case FR_NOT_ENABLED:     return "卡没挂上";
    case FR_TIMEOUT:         return "卡超时";
    case SAVE_VERIFY:        return "回读不符";
    case SAVE_WRITE:         return "写入失败";
    case SAVE_SYNC:          return "同步失败";
    case SAVE_CLOSE:         return "关闭失败";
    case SAVE_READBACK:      return "回读失败";
    default:                 return "写卡失败";
  }
}

static void draw_settings_header(void) {
  fill_rect(138, 2, 98, 18, C_BG);
  if (settings_save_failed) {
    const char *why = settings_reason();
    int w = text_width_utf8(why, 232);
    draw_utf8(146, 6, why, 0xFBE0, 232);
    /* 后面跟两/三位错误码，方便用户回报到底是哪一步写不进 */
    char code[6];
    code[0] = 'E';
    code[1] = "0123456789ABCDEF"[(settings_err >> 4) & 15];
    code[2] = "0123456789ABCDEF"[settings_err & 15];
    /* 路径后缀：·M = Music/MUSIC.CFG，·根 = 根目录。旧版只报最后试的
       根目录结果，Music/ 那份的真实错误被掩盖（v0.6.23 改报主路径）。 */
    const char *sfx = settings_err_path ? "·根" : "·M";
    code[3] = 0;
    int cw = text_width_utf8(code, 232);
    if (146 + w + cw + 2 <= 232) {
      draw_utf8(146 + w + 2, 6, code, 0xFBE0, 232);
      if (146 + w + cw + 2 + text_width_utf8(sfx, 232) <= 234)
        draw_utf8(146 + w + cw + 2, 6, sfx, 0xFBE0, 234);
    }
  } else {
    draw_utf8(146, 6, "已自动保存", C_DIM, 232);
  }
}

static void draw_settings(int sel) {
  clear(C_BG);
  draw_utf8(8, 6, "设置", C_ACC2, 120);
  draw_settings_header();
  fill_rect(0, 24, 240, 1, C_EDGE);
  for (int i = 0; i < SETTING_ROWS; i++) draw_setting_row(i, i == sel);
  draw_utf8(8, 146, "上下选择 A开关 B返回 SEL重存", C_DIM, 234);
}

/* v0.7.7 现代主题行背景存档：蓝条画上前把该行背景（渐变+圆+
   网格）DMA 存进 cover_buf（列表里封面缓存随移动失效，可复用），
   擦旧行时 DMA 贴回，不再整带重算 modern_bg（慢且闪）。
   两槽轮换：新行存档不能覆盖还没擦的旧行背景。 */
static short list_bg_idx[2] = { -1, -1 };
static short list_bg_y[2] = { -1, -1 };
static void list_bg_copy_clip(int y0, int slot, int to_vram,
                              int skip_top, int skip_bot);
static void list_bg_copy(int y0, int slot, int to_vram) {
  list_bg_copy_clip(y0, slot, to_vram, 0, 0);
}
static void list_bg_copy_clip(int y0, int slot, int to_vram,
                              int skip_top, int skip_bot) {
  u16 *buf = cover_buf + slot * 240 * 15;
  for (int yy = skip_top; yy < 15 - skip_bot; yy++) {
    REG_DMA3CNT = 0;
    REG_DMA3SAD = to_vram ? (u32)(buf + yy * 240)
                          : (u32)(VRAM + (y0 + yy) * 240);
    REG_DMA3DAD = to_vram ? (u32)(VRAM + (y0 + yy) * 240)
                          : (u32)(buf + yy * 240);
    REG_DMA3CNT = 0x80000000u | 240;
    while (REG_DMA3CNT & 0x80000000u) { }
  }
}
static void list_bg_save(int idx, int y) {
  int y0 = y - 2;
  for (int i = 0; i < 2; i++)
    if (list_bg_idx[i] == idx && list_bg_y[i] == y0) return;
  /* 别覆盖上一选中行背景（马上要擦它恢复）：优先空槽，
     否则覆盖不是最近存档的那槽。 */
  static int list_bg_last = -1;
  int slot;
  if (list_bg_idx[0] < 0) slot = 0;
  else if (list_bg_idx[1] < 0) slot = 1;
  else slot = (list_bg_idx[0] == list_bg_last) ? 1 : 0;
  list_bg_last = idx;
  list_bg_copy(y0, slot, 0);
  list_bg_idx[slot] = idx;
  list_bg_y[slot] = y0;
  cover_cache_valid = 0;   /* cover_buf 已被行背景占用 */
}
static int list_bg_restore(int idx, int y, int skip_top, int skip_bot) {
  int y0 = y - 2;
  for (int i = 0; i < 2; i++) {
    if (list_bg_idx[i] == idx && list_bg_y[i] == y0) {
      list_bg_copy_clip(y0, i, 1, skip_top, skip_bot);
      return 1;
    }
  }
  return 0;
}

static void draw_list_row(int idx) {
  if (idx < 0 || idx >= ncount) return;
  int i = idx - top;
  if (i < 0 || i >= list_rows) return;
  char num[4];
  num[0] = '0' + ((idx + 1) / 100) % 10;
  num[1] = '0' + ((idx + 1) / 10) % 10;
  num[2] = '0' + (idx + 1) % 10;
  num[3] = 0;
  int y = (ui_theme == 0) ? (32 + i * 12) : (38 + i * 14);
  if (ui_theme == 0) {
    if (idx == sel) {
      fill_round_rect(4, y - 1, 232, 13, 2, C_SEL);
      fill_rect(4, y - 1, 3, 13, C_ACC2);
    }
  } else {
    if (idx == sel) {
      list_bg_save(idx, y);
      fill_round_rect(4, y - 2, 232, 15, 3, 0x4A69);
      fill_rect(4, y - 2, 2, 15, C_ACC);
    }
  }
  draw_text(8, y, num, idx == sel ? (ui_theme ? C_ACC : C_ACC2) : C_DIM);
  int x = 36;
  if (songs[idx].dir) {
    char tag[24];
    const char *dn = dir_name(songs[idx].dir);
    int n = 0;
    tag[n++] = '[';
    while (dn[n-1] && n < 18) { tag[n] = dn[n-1]; n++; }
    tag[n++] = ']'; tag[n++] = ' '; tag[n] = 0;
    x = draw_utf8(x, y, tag, C_DIM, 140);
  }
  draw_utf8(x, y, row_display_name(idx), idx == sel ? C_FG : C_DIM, 232);
}

static int list_row_y(int idx) {
  int i = idx - top;
  if (i < 0 || i >= list_rows) return -1;
  return (ui_theme == 0) ? (32 + i * 12) : (38 + i * 14);
}

static void draw_ui(void) {
  /* v0.7.7：整页重绘（滚动/翻页/回列表）从消隐期开始画，避免
     扫描线扫过清屏中间态造成整页/蓝条闪烁。 */
  wait_vblank_start();
  cd_sprite_hide();
  g_clip_y1 = 159;
  clear(C_BG);
  if (ui_theme == 0) {
    draw_header();
    fill_rect(0, 12, 240, 1, C_EDGE);
    draw_utf8(6, 17, "音乐库", C_ACC2, 120);
    draw_utf8(70, 17, status, C_DIM, 236);
    for (int i = 0; i < ncount && i < list_rows; i++) draw_list_row(top + i);
    if (opt_hints) draw_utf8(6, 144, "A播放 SELECT看书 L+R+START菜单", C_DIM, 236);
  } else {
    modern_bg();
    modern_header();
    draw_utf8(8, 20, "音乐库", C_ACC, 120);
    draw_utf8(64, 20, status, C_DIM, 176);
    for (int i = 0; i < ncount && i < list_rows; i++) draw_list_row(top + i);
    if (opt_hints) draw_utf8(8, 144, "A播放 SELECT看书 L+R+START菜单", C_DIM, 236);
  }
}

/* v0.7.7 蓝条闪烁修复。旧版在任意扫描线位置先整带填背景色擦掉
   旧蓝条、再重画 4 行文字（耗时数毫秒），真机扫描线正好扫过
   擦除中间态时蓝条消失一瞬，每次移动选中都闪一下（用户真机
   反馈）。新版三招：1) 等消隐期开始再重绘，中间态扫不到；
   2) 只重绘旧/新两行，不整带擦、不碰邻行；3) 先画新蓝条
   再擦旧行，任何时刻至少一条蓝条在屏上。 */
static void list_erase_row(int idx, int dir) {
  /* dir>0 新行在下、dir<0 新行在上。蓝条高比行距多 1px，
     与新蓝条重叠的那 1 行不能擦（新条已先画好）。 */
  int y = list_row_y(idx);
  if (y < 0) return;
  int y0 = (ui_theme == 0) ? y - 1 : y - 2;
  int h = (ui_theme == 0) ? 13 : 15;
  int skip_top = (dir < 0) ? 1 : 0;
  int skip_bot = (dir > 0) ? 1 : 0;
  if (ui_theme == 0) {
    fill_rect(0, y0 + skip_top, 240, h - skip_top - skip_bot, C_BG);
  } else if (!list_bg_restore(idx, y, skip_top, skip_bot)) {
    y0 += skip_top; h -= skip_top + skip_bot;
    g_clip_y0 = (s16)y0;
    g_clip_y1 = (s16)(y0 + h - 1);
    modern_bg();
    g_clip_y0 = 0;
    g_clip_y1 = 159;
  }
}
static void list_repaint_rows(int a, int b) {
  /* a=旧选中，b=新选中（调用方保证 sel 已是 b） */
  if (a == b) return;
  wait_vblank_start();
  draw_list_row(b);          /* 新蓝条先上屏（蓝底盖住旧文字） */
  list_erase_row(a, b > a ? 1 : -1);  /* 再擦旧行（避开重叠行） */
  draw_list_row(a);
}

/* ---- 曲库扫描（v0.6.24：256 首 + 一层子文件夹 + TITLES.TXT 中文名） ---- */
static int ci_cmp(const char *a, const char *b) {
  while (*a && *b) {
    int ca = *a++, cb = *b++;
    if (ca >= 'a' && ca <= 'z') ca -= 32;
    if (cb >= 'a' && cb <= 'z') cb -= 32;
    if (ca != cb) return ca - cb;
  }
  return (u8)*a - (u8)*b;
}
static const char *pick_name(int maxlen) {
  if ((int)strlen(fno.fname) <= maxlen) return fno.fname;
  if (fno.altname[0]) return fno.altname;
  return fno.fname;
}
static void add_song(int d) {
  if (ncount >= MAX_SONGS) return;
  const char *name = pick_name(90);
  u16 off = pool_add(name);
  if (off == 0xFFFF && fno.altname[0] && name != fno.altname)
    off = pool_add(fno.altname);
  if (off == 0xFFFF) return;
  songs[ncount].name_off = off;
  songs[ncount].title_off = 0;
  songs[ncount].dir = (u8)d;
  songs[ncount].pad = 0;
  ncount++;
}
static void scan_dir_songs(const char *path, int d) {
  DIR dd;
  if (f_opendir(&dd, path) != FR_OK) return;
  while (f_readdir(&dd, &fno) == FR_OK && fno.fname[0]) {
    if (fno.fattrib & AM_DIR) continue;
    if (!has_audio(fno.fname)) continue;
    add_song(d);
    if (ncount >= MAX_SONGS) break;
  }
  f_closedir(&dd);
}
/* TITLES.TXT 格式（UTF-8，一行一首，坏行跳过）：
     主名<TAB>中文歌名            （MUSIC/ 根目录的歌）
     子文件夹/主名<TAB>中文歌名    （子文件夹里的歌，同名不串）
   主名可带 .WAV/.MP3 后缀，大小写不敏感；# 开头是注释。
   只记标题在文件中的偏移，显示时按需读，256 首不占标题内存。 */
static int title_key_match(int idx, const char *key) {
  char base[96];
  song_base_name(idx, base, sizeof(base));
  const char *slash = 0;
  for (const char *q = key; *q; q++) if (*q == '/') slash = q;
  if (songs[idx].dir) {
    if (!slash) return 0;
    int dn = (int)(slash - key);
    const char *dname = dir_name(songs[idx].dir);
    if ((int)strlen(dname) != dn) return 0;
    for (int i = 0; i < dn; i++) {
      int ca = key[i], cb = dname[i];
      if (ca >= 'a' && ca <= 'z') ca -= 32;
      if (cb >= 'a' && cb <= 'z') cb -= 32;
      if (ca != cb) return 0;
    }
    return ci_cmp(slash + 1, base) == 0;
  }
  if (slash) return 0;
  return ci_cmp(key, base) == 0;
}
static void load_titles(void) {
  FIL f;
  if (f_open(&f, MUSIC_DIR "/TITLES.TXT", FA_READ) != FR_OK) return;
  char line[192];
  int llen = 0;
  u32 line_off = 0, file_off = 0;
  int first = 1;
  for (;;) {
    UINT br = 0;
    if (f_read(&f, inbuf, sizeof(inbuf), &br) != FR_OK || !br) break;
    for (UINT i = 0; i < br; i++, file_off++) {
      char c = (char)inbuf[i];
      if (c != '\n') {
        if (llen < (int)sizeof(line) - 1) line[llen++] = c;
        continue;
      }
      line[llen] = 0;
      char *q = line;
      if (first && (u8)q[0] == 0xEF && (u8)q[1] == 0xBB && (u8)q[2] == 0xBF) q += 3;
      first = 0;
      while (*q == ' ' || *q == '\t') q++;
      char *tab = 0;
      for (char *t = q; *t; t++) if (*t == '\t') { tab = t; break; }
      if (*q && *q != '#' && tab && tab[1] && tab[1] != '\r') {
        u32 title_off = line_off + (u32)(tab - line) + 1;
        *tab = 0;
        int kn = (int)strlen(q);
        while (kn > 0 && (q[kn-1] == ' ' || q[kn-1] == '\r')) q[--kn] = 0;
        for (int i = 0; i < kn; i++) if (q[i] == '\\') q[i] = '/';
        if (kn > 4 && q[kn-4] == '.' &&
            (ci_cmp(q + kn - 3, "WAV") == 0 || ci_cmp(q + kn - 3, "MP3") == 0))
          q[kn-4] = 0;
        if (title_off + 1 <= 0xFFFE) {
          for (int i = 0; i < ncount; i++) {
            if (!songs[i].title_off && title_key_match(i, q)) {
              songs[i].title_off = (u16)(title_off + 1);
              break;
            }
          }
        }
      }
      llen = 0;
      line_off = file_off + 1;
    }
  }
  /* 最后一行没换行也处理：偏移已记，标题读取靠换行/EOF 截断 */
  if (llen > 0) {
    line[llen] = 0;
    char *q = line;
    if (first && (u8)q[0] == 0xEF && (u8)q[1] == 0xBB && (u8)q[2] == 0xBF) q += 3;
    while (*q == ' ' || *q == '\t') q++;
    char *tab = 0;
    for (char *t = q; *t; t++) if (*t == '\t') { tab = t; break; }
    if (*q && *q != '#' && tab && tab[1]) {
      u32 title_off = line_off + (u32)(tab - line) + 1;
      *tab = 0;
      int kn = (int)strlen(q);
      while (kn > 0 && (q[kn-1] == ' ' || q[kn-1] == '\r')) q[--kn] = 0;
      for (int i = 0; i < kn; i++) if (q[i] == '\\') q[i] = '/';
      if (kn > 4 && q[kn-4] == '.' &&
          (ci_cmp(q + kn - 3, "WAV") == 0 || ci_cmp(q + kn - 3, "MP3") == 0))
        q[kn-4] = 0;
      if (title_off + 1 <= 0xFFFE)
        for (int i = 0; i < ncount; i++)
          if (!songs[i].title_off && title_key_match(i, q)) {
            songs[i].title_off = (u16)(title_off + 1);
            break;
          }
    }
  }
  f_close(&f);
}
static void scan_songs(void) {
  ncount = 0; sel = 0; top = 0;
  str_pool_used = 0;
  title_cache_clear();
  dir_name_off[0] = pool_add("");
  ndirs = 1;
  strcpy(status, "扫描中");
  if (f_opendir(&dir, MUSIC_DIR) != FR_OK) { strcpy(status, "没有 Music 文件夹"); return; }
  while (f_readdir(&dir, &fno) == FR_OK && fno.fname[0]) {
    if (!(fno.fattrib & AM_DIR)) continue;
    if (fno.fname[0] == '.') continue;
    if (fno.fattrib & (AM_HID | AM_SYS)) continue;
    if (ndirs >= MAX_DIRS) continue;
    const char *name = pick_name(32);
    int dup = 0;
    for (int i = 1; i < ndirs; i++)
      if (ci_cmp(dir_name(i), name) == 0) { dup = 1; break; }
    if (dup) continue;
    u16 off = pool_add(name);
    if (off == 0xFFFF && fno.altname[0] && name != fno.altname)
      off = pool_add(fno.altname);
    if (off == 0xFFFF) continue;
    dir_name_off[ndirs++] = off;
  }
  f_closedir(&dir);
  /* 子文件夹按名称序 */
  for (int i = 2; i < ndirs; i++) {
    u16 v = dir_name_off[i];
    int j = i - 1;
    while (j >= 1 && ci_cmp(str_pool + dir_name_off[j], str_pool + v) > 0) {
      dir_name_off[j+1] = dir_name_off[j]; j--;
    }
    dir_name_off[j+1] = v;
  }
  /* 文件夹优先：先扫子文件夹（专辑），再扫根目录；总量上限 256 */
  for (int d = 1; d < ndirs && ncount < MAX_SONGS; d++) {
    char path[64];
    strcpy(path, MUSIC_DIR "/");
    strcat(path, dir_name(d));
    scan_dir_songs(path, d);
  }
  if (ncount < MAX_SONGS) scan_dir_songs(MUSIC_DIR, 0);
  /* 稳定排序：子文件夹（按文件夹序）优先，根目录最后，同组按文件名序 */
  for (int i = 1; i < ncount; i++) {
    SongEntry v = songs[i];
    int rv = v.dir ? v.dir : MAX_DIRS;
    int j = i - 1;
    while (j >= 0) {
      int rj = songs[j].dir ? songs[j].dir : MAX_DIRS;
      if (rj < rv) break;
      if (rj == rv && ci_cmp(song_file_name(j), str_pool + v.name_off) <= 0) break;
      songs[j+1] = songs[j]; j--;
    }
    songs[j+1] = v;
  }
  load_titles();
  if (!ncount) { strcpy(status, "Music 文件夹是空的"); return; }
  /* 状态行报总数：共NNN首 */
  strcpy(status, "共");
  char *st = status + strlen(status);
  int n = ncount;
  if (n >= 100) *st++ = (char)('0' + n / 100);
  if (n >= 10) *st++ = (char)('0' + (n / 10) % 10);
  *st++ = (char)('0' + n % 10);
  strcpy(st, "首");
}

#define SETTINGS_PATH MUSIC_DIR "/MUSIC.CFG"
#define SETTINGS_PATH_ROOT "MUSIC.CFG"

static u8 settings_value(void) {
  return (u8)((opt_hints ? 1 : 0) | (opt_lyrics ? 2 : 0) | (opt_art ? 4 : 0) |
              (ui_theme ? 8 : 0) | (opt_loop ? 16 : 0) |
              ((vol_level & 3) << 5) | (opt_hifi ? 0x80 : 0));
}

static int settings_read_back(const char *path, u8 want) {
  FIL f;
  UINT br = 0;
  u8 v = 0;
  if (f_open(&f, path, FA_READ) != FR_OK) return SAVE_READBACK;
  FRESULT r = f_read(&f, &v, 1, &br);
  f_close(&f);
  if (r != FR_OK || br != 1) return SAVE_READBACK;
  return (v == want) ? 0 : SAVE_VERIFY;
}

static void apply_settings_byte(u8 v) {
  opt_hints = (v & 1) ? 1 : 0;
  opt_lyrics = (v & 2) ? 1 : 0;
  opt_art = (v & 4) ? 1 : 0;
  apply_theme((v & 8) ? 1 : 0);
  opt_loop = (v & 16) ? 1 : 0;
  vol_level = (u8)((v >> 5) & 3);
  if (vol_level > 2) vol_level = 0;
  opt_hifi = (v & 0x80) ? 1 : 0;
}

static void load_settings(void) {
  FIL f;
  UINT br = 0;
  u8 v = 0;
  /* 先在 Music/ 里找；没有再看卡根目录（写保护卡的兜底位置，用户可以手动放一份） */
  if (f_open(&f, SETTINGS_PATH, FA_READ) != FR_OK &&
      f_open(&f, SETTINGS_PATH_ROOT, FA_READ) != FR_OK) return;
  if (f_read(&f, &v, 1, &br) == FR_OK && br == 1) apply_settings_byte(v);
  f_close(&f);
}

/* 返回 1 = 确实落盘并通过回读校验。写完必须回读，否则卡写保护 / 写失败时
   用户会以为设置存住了，下次开机又变回默认值。
   写不进卡的原因要能看见：只读/写保护、卡满、目录问题、回读不符分开报。 */

/* 写卡失败原因码：FatFs 的 FRESULT，或 SAVE_VERIFY 表示写了但回读不一致 */

/* 写一份配置。先原地改已有文件（不需要新簇，卡满也能改），没有再新建。
   每一步的错误都单独返回（打开=FRESULT，写/同步/关闭/回读=SAVE_*），
   旧版把 f_write/f_sync/f_close 的错误全吞掉，最后只剩一个含糊的 E01。 */
static int settings_write_one(const char *path) {
  FIL f;
  UINT bw = 0;
  FRESULT r;
  u8 v = settings_value();
  r = f_open(&f, path, FA_WRITE | FA_OPEN_EXISTING);
  if (r == FR_OK) {
    r = f_lseek(&f, 0);
    if (r != FR_OK) { f_close(&f); return (int)r; }
  } else {
    r = f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS);
    if (r != FR_OK) return (int)r;
  }
  r = f_write(&f, &v, 1, &bw);
  if (r != FR_OK || bw != 1) { f_close(&f); return SAVE_WRITE; }
  if (f_truncate(&f) != FR_OK || f_sync(&f) != FR_OK) {
    f_close(&f);
    return SAVE_SYNC;
  }
  if (f_close(&f) != FR_OK) return SAVE_CLOSE;
  return settings_read_back(path, v);
}

/* 先写 Music/MUSIC.CFG，失败再试根目录兜底。两条都失败时报 Music/ 那条
   的错误（主路径），旧版报最后试的根目录结果，真实原因被掩盖。 */
static int save_settings_pass(void) {
  int r = settings_write_one(SETTINGS_PATH);
  if (!r) return 0;
  int r_root = settings_write_one(SETTINGS_PATH_ROOT);
  if (!r_root) return 0;
  settings_err_path = 0;
  return r;
}

static void audio_topup(void);
static int save_settings(void) {
  audio_topup();   /* v0.7.2：写卡重试可能很久，先把音频缓冲补满 */
  /* Chis 卡写 SD 对齐上游固件 Chis 版的做法（v0.6.23，真机 E01 根源候选）：
     上游除载入 ROM 外 slowsd 恒为 true，写扇区走 w0 慢镜像写寄存器
     (0x09000000, WS0 4/2)；播放器 slowsd=false，写走 w1 快镜像
     (0x0B000000, WS1 2/1)，写寄存器的时钟脉冲更短，Chis CPLD/卡可能
     跟不上。读路径在 SUPERCHIS_IO 下 w0/w1 是同一例程，改 slowsd
     不影响读速与 CD 流畅。另上游构建带 SD_PREERASE_BLOCKS_WRITE
     (ACMD23 预擦除)，播放器构建已同步补上（见 build_v058.sh）。
     尝试顺序：1) 上游等价路径 2) 旧快镜像路径 3) bit2 极性重试。
     全失败时报第 1 条（上游等价路径）的主路径错误，一步可判定。 */
  bool slow0 = slowsd;
  slowsd = true;
  set_supercard_mode(MAPPED_SDRAM, true, true);
  int r = save_settings_pass();
  if (r) {
    slowsd = false;
    r = save_settings_pass();
  }
  if (r) {
    slowsd = true;
    set_supercard_mode(MAPPED_SDRAM, false, true);
    r = save_settings_pass();
    set_supercard_mode(MAPPED_SDRAM, true, true);
  }
  slowsd = slow0;
  if (!r) { settings_save_failed = 0; settings_err = 0; return 1; }
  /* 全失败：用上游等价路径再跑一遍拿确定性的诊断码（也给卡一次
     恢复到正常模式后重试的机会）。设置值本身已在内存里生效，
     本次开机内调节不回退，只是没落盘。 */
  slowsd = true;
  set_supercard_mode(MAPPED_SDRAM, true, true);
  r = save_settings_pass();
  slowsd = slow0;
  if (!r) { settings_save_failed = 0; settings_err = 0; return 1; }
  settings_save_failed = 1;
  settings_err = (u8)r;
  return 0;
}

static void player_play(void) {
  play_idx = sel;
  u32 start_at = 0;
  int pre = (pcm_preload_valid && pcm_preload_sel == sel);
  if (pre && resume_sel == sel) pre = 0;   /* 预载的 bank0 是曲首，续播要从中间来 */
  if (pre) {
    /* bank 0 is already in RAM and wavfile is still open */
    pcm_preload_valid = 0;
    pcm_preload_sel = -1;
    /* bank1/2 下面会重新填，bank3..5 必须是空的：不清的话上一首的
       ready 块会被 IRQ 当成新歌的后续播出来，fill_step 还会因为
       banks_ahead() 数到陈旧块而不补新数据（v0.6.23 真机串歌根源）。 */
    for (int i = 1; i < PCM_BANKS; i++) {
      bank_ready[i] = 0; bank_end[i] = 0;
      bank_len[i] = 0; bank_start[i] = 0;
    }
    fill_reset_state();
    make_title();   /* 预载时 play_idx 可能还是上一首，标题按当前 sel 重取 */
  } else {
    cancel_preload();
    char song_path[160];
    make_song_path(song_path, sel);
    if (!wav_open(song_path, &wav)) { play_idx = -1; strcpy(status, "读取失败"); return; }
    make_title();
    for (int i = 0; i < PCM_BANKS; i++) {
      bank_ready[i] = 0; bank_end[i] = 0;
      bank_len[i] = 0; bank_start[i] = 0;
    }
    audio_done = 0;
    /* 续播：先定位，再预填，别先灌一段开头又跳走。 */
    if (resume_sel == sel && resume_pos > (u32)wav.rate &&
        resume_pos + (u32)wav.rate < wav.samples) {
      start_at = resume_pos;
      f_lseek(&wavfile, wav.data_off + start_at * frame_bytes);
      wav_read = start_at * frame_bytes;
      in_pos = in_frames = 0;
      wav_eof = 0;
      for (int i = 0; i < PCM_BANKS; i++) bank_start[i] = start_at;
    }
    fill_bank(0);
    if (bank_len[0] < 4) {
      f_close(&wavfile);
      play_idx = -1;
      strcpy(status, "空 WAV");
      draw_ui();
      return;
    }
  }
  irq_count = 0;
  view = VIEW_COVER;
  screen_off = 0;
  REG_DISPCNT = 0x0403;
  strcpy(status, "播放中");
  /* Prepare both PCM banks and all artwork before the first sample plays.
     The old order started audio before a 32 KiB + cover/LRC read, so a slow
     card could underrun before player_loop() had a chance to refill. */
  draw_start_splash();
  /* Two banks are enough to start; player_loop() fills banks 2/3 while
     bank 0 plays, which shortens the A->sound delay. */
  /* 3 块 = 1.5 s 起播缓冲：封面 28 KB + LRC 的读盘全花在这段里也不断音。 */
  for (int i = 1; i < 3; i++) fill_bank(i);
  fill_reset_state();
  audio_done = 0;
  /* Start the DMA before the artwork/LRC reads: 1.5 s of PCM is already
     buffered, so the cover and lyric reads cannot delay the first sample. */
  audio_start();
  /* 读封面 / LRC 期间绝不能关 REG_IE：Timer1 被挡住一拍，DMA 就会把上一块
     再放一遍，带封面的歌起播时听到的"卡一下"就是这么来的。 */
  load_cover();
  load_lrc();
  redraw_view_synced();
  if (start_at) {
    char t1[12], msg[32];
    fmt_time(t1, start_at / (wav.rate ? wav.rate : 1));
    strcpy(msg, "RESUME ");
    strcat(msg, t1);
    show_toast(msg);
  }
  resume_sel = -1;
  resume_pos = 0;
}

static void player_switch(int delta) {
  /* 手动切歌绕回：最后一首下一首回第一首、第一首上一首去最后一首；
     只有一首时切歌即重播该首（v0.7.4 统一）。 */
  if (ncount < 1) return;
  audio_stop();
  f_close(&wavfile);
  cancel_preload();
  pcm_preload_valid = 0;
  pcm_preload_sel = -1;
  cover_cache_valid = 0;
  cover_cache_sel = -1;
  sel += delta;
  if (sel < 0) sel = ncount - 1;
  if (sel >= ncount) sel = 0;
  if (sel < top) top = sel;
  if (sel >= top + list_rows) top = sel - list_rows + 1;
  player_play();
}

/* ---- v0.7.0 合并版：后台播放（阅读/列表/设置中音乐不断） ---- */
static int start_song_background(int idx, int move_cursor) {
  if (idx < 0 || idx >= ncount) return 0;
  if (is_mp3(song_file_name(idx))) return 0;
  audio_stop();
  f_close(&wavfile);
  cancel_preload();
  pcm_preload_valid = 0;
  pcm_preload_sel = -1;
  cover_cache_valid = 0;
  cover_cache_sel = -1;
  lrc_loaded = 0;
  play_idx = idx;
  if (move_cursor) {
    sel = idx;
    if (sel < top) top = sel;
    if (sel >= top + list_rows) top = sel - list_rows + 1;
  }
  char song_path[160];
  make_song_path(song_path, idx);
  if (!wav_open(song_path, &wav)) {
    play_idx = -1;
    strcpy(status, "读取失败");
    return 0;
  }
  make_title();
  for (int i = 0; i < PCM_BANKS; i++) {
    bank_ready[i] = 0; bank_end[i] = 0;
    bank_len[i] = 0; bank_start[i] = 0;
  }
  audio_done = 0;
  fill_bank(0);
  if (bank_len[0] < 4) {
    f_close(&wavfile);
    play_idx = -1;
    strcpy(status, "空 WAV");
    return 0;
  }
  fill_bank(1);
  fill_reset_state();
  audio_done = 0;
  irq_count = 0;
  strcpy(status, "播放中");
  resume_sel = -1;
  resume_pos = 0;
  audio_start();
  return 1;
}

/* 阅读器菜单/组合键回调（reader.c extern）。 */
int music_state(void) {
  if (!audio_playing) return 0;
  return audio_paused ? 2 : 1;
}
void music_toggle(void) {
  if (audio_playing) { set_paused(!audio_paused); return; }
  int idx = (play_idx >= 0) ? play_idx : sel;
  if (ncount) start_song_background(idx, 1);
}
void music_next(void) {
  if (!ncount) return;
  int start = (play_idx >= 0) ? play_idx : sel - 1;
  for (int k = 1; k <= ncount; k++) {
    int idx = (start + k) % ncount;
    if (start_song_background(idx, 1)) return;
  }
}
void music_status(char *out, unsigned n) {
  if (!audio_playing || !n) { if (n) out[0] = 0; return; }
  const char *pre = "音乐：";
  const char *suf = audio_paused ? " 已暂停" : " 播放中";
  unsigned o = 0;
  while (pre[o] && o + 1 < n) { out[o] = pre[o]; o++; }
  unsigned ti = 0;
  while (song_title[ti] && o + 1 < n) out[o++] = song_title[ti++];
  if (song_title[ti]) {
    /* 标题被缓冲截断：回退到完整 UTF-8 字符，别让阅读器解码读过界 */
    while (o > 0 && ((u8)out[o-1] & 0xC0) == 0x80) o--;
    if (o > 0 && (u8)out[o-1] >= 0xC0) o--;
  }
  for (unsigned i = 0; suf[i] && o + 1 < n; i++) out[o++] = suf[i];
  out[o] = 0;
}

/* 非播放页的音频服务：补 bank + 曲终自动下一首/单曲循环。
   阅读、列表、设置每帧调用；重操作（翻页排版/跳10%/书签写卡）前
   调用方先 audio_topup() 把缓冲补满。 */
static void audio_topup(void) {
  int guard = 0;
  while (audio_playing && !audio_paused && banks_ahead() < PCM_BANKS - 1 &&
         guard++ < 48) {
    int before = banks_ahead();
    fill_step_ahead(12, PCM_BANKS - 1);
    if (banks_ahead() == before && wav_eof) break;
  }
}
static void audio_service_bg_ex(int move_cursor, int chunks) {
  timer_poll();
  if (audio_done && !audio_end_reported) {
    audio_end_reported = 1;
    if (audio_done == 1 && opt_loop && play_idx >= 0) {
      seek_to(0);
      audio_done = 0;
      audio_end_reported = 0;
    } else if (audio_done == 1 && play_idx >= 0 && ncount > 0) {
      /* v0.7.4：顺序播放绕回列表开头（跨子文件夹同样按列表序绕回）；
         坏 WAV/MP3 逐首跳过。最多试 ncount 首（含绕回后最后试到
         刚播完这首本身：只有一首、或其余全坏时重播它），全坏则
         停下，不死循环。 */
      int started = 0;
      int from = play_idx;
      for (int k = 1; k <= ncount; k++) {
        int idx = (from + k) % ncount;
        if (start_song_background(idx, move_cursor)) { started = 1; break; }
      }
      if (started) {
        audio_done = 0;
        audio_end_reported = 0;
      } else {
        audio_stop();
        strcpy(status, "结束");
      }
    } else {
      audio_stop();
      strcpy(status, audio_done == 1 ? "结束" : "欠载");
    }
  }
  if (audio_playing && !audio_paused)
    fill_step(chunks);   /* fill_step 内部按 banks_ahead 门限停 */
}
static void audio_service_bg(int move_cursor) { audio_service_bg_ex(move_cursor, 12); }


static u16 prev_keys;
/* ---- v0.7.5 快捷菜单：L+R+START 返回固件页 ----
   SuperFW 固件默认 ingame 热键就是 L+R+Start，但靠补丁 trampoline
   生效；播放器未打补丁时按了没反应，所以播放器自己实现同一热键。
   返回机制逐行对照固件 src/ingame.S 的 reset_fw / clear_and_reset：
     SUPERCHIS_IO 时 mov r0,0x100 调 set_cpld_mode 共 8 次
       （8 次 write_supercard_mode(0x100) 清 NOR 映射）
     mov r0,0 调 set_cpld_mode（FW mapped, read-only）
       （= write_supercard_mode(0)，与播放器驱动同一寄存器 0x09FFFFFE、
         同一解锁序列 A55A,A55A,mode,mode）
     clear_and_reset：设 SVC/系统栈 -> 拷复位桩到 IWRAM 尾 ->
       RegisterRamReset(0xFF) -> 清 0x03FFFFFA -> SoftReset
   SD 版固件 reset_fw 没有 0x100 那段（无 NOR 映射可清），只有
   mode 0 + clear_and_reset；本播放器构建为 SUPERCHIS_IO，按 Chis
   序列执行（用户卡为 Chis）。重启播放器则不切映射，把模式恢复到
   固件启动时的 SDRAM 只读（mode 1）后走同一 clear_and_reset，
   从 SDRAM 里的播放器镜像重新启动。 */
#define QM_KEYS (KEY_L | KEY_R | KEY_START)
#define QM_WINDOW 30   /* 单键动作防误触窗口 30 帧≈0.5 秒（点按松开即派发）；不限制三键集齐时限 */
static u8 qm_latched;
static u8 qm_pending;   /* v0.7.7：长耗时路径里锁存到的组合键待处理 */
/* v0.7.6 真机修复：旧版要求三键在 12 帧（约 0.2 秒）内先后按下，
   真人先按住 L+R 再按 START（最自然按法）、或三键间隔稍长，
   press_frame 差超窗口就永远不触发，START 还被派发进设置——
   用户真机实测「没有返回固件页，直接进设置了」。
   新规则纯电平判定：任意先后、间隔多久，只要某一刻三键同时
   按住就弹菜单。锁存到任一键松开，避免取消菜单后还按着重复
   触发；松开一键再重新集齐视为新的一次。 */
/* v0.7.7：组合键锁存与消费分离。阅读翻页排版/全屏重绘等长耗时
   路径期间主循环轮询不到按键，真人点按三键可能整段落在忙碌窗
   口里被漏掉（列表循环快所以没事，看小说时弹不出菜单）。
   qm_latch_poll 在 wait_vblank/timer_poll/音频填充等频繁路径里
   顺手锁存，主循环下一次 quick_hotkey_poll 消费。 */
static void qm_latch_poll(void) {
  u16 held = (~REG_KEYINPUT) & 0x03FF;
  if ((held & QM_KEYS) != QM_KEYS) { qm_latched = 0; return; }
  if (!qm_latched) { qm_latched = 1; qm_pending = 1; }
}
static int quick_hotkey_poll(void) {
  qm_latch_poll();
  if (!qm_pending) return 0;
  qm_pending = 0;
  return 1;
}
/* START 是否正被 L/R 挡住：任一肩键按住时 START 动作必须暂缓，
   等第三键集齐弹菜单，或肩键/START 松开后再派发，绝不抢跑。 */
static int qm_start_blocked(void) {
  u16 held = (~REG_KEYINPUT) & 0x03FF;
  return (held & KEY_START) && (held & (KEY_L | KEY_R));
}

static void __attribute__((noreturn)) system_reset(int to_firmware) {
  REG_IME = 0;
  REG_IE = 0;
  REG_DMA1CNT_H = 0;
  REG_TM1CNT_H = 0;
  REG_TM0CNT_H = 0;
  REG_SOUNDCNT_X = 0;
  REG_DISPCNT = 0x0080;
  if (to_firmware) {
    /* ingame.S reset_fw: mov r0,0x100 后 8 次 set_cpld_mode，
       每次写 A55A,A55A,0x100,0x100（write_supercard_mode 同序列）。
       注：驱动的 reset_superchis_normap 每步只写一次 0x100，
       与 ingame.S 不完全一致，这里严格按固件序列写。 */
    for (int i = 0; i < 8; i++) write_supercard_mode(0x100);
    write_supercard_mode(0);    /* ingame.S: set_cpld_mode(0) FW 只读映射 */
  } else {
    /* 重启播放器：恢复固件启动时的 SDRAM 只读映射（mode 1）。 */
    set_supercard_mode(MAPPED_SDRAM, false, false);
  }
  /* clear_and_reset（固件 ingame.S 同名例程逐行对照）。
     本函数在 EWRAM 执行，切映射后 ROM 区已是固件，EWRAM 代码不受
     影响；复位桩拷到 IWRAM 尾再清内存软复位。 */
  __asm__ volatile(
    "mov r0, #0xD3\n"
    "msr cpsr_cf, r0\n"
    "ldr sp, =0x03007FE0\n"
    "mov r0, #0x9F\n"
    "msr cpsr_cf, r0\n"
    "ldr sp, =0x03007f00\n"
    "adr r0, 1f\n"
    "ldr r1, =0x03007f00\n"
    "mov r2, #8\n"
    "swi 0x0C0000\n"          /* CpuFastSet：拷复位桩到 IWRAM 尾 */
    "ldr r1, =0x03007f00\n"
    "bx r1\n"
    "1:\n"
    "mov r0, #0xFF\n"
    "swi 0x010000\n"          /* RegisterRamReset：清全部内存 */
    "mov r0, #0x04000000\n"
    "mov r1, #0\n"
    "strb r1, [r0, #-6]\n"    /* 0x03FFFFFA：复位后进 ROM 而非 BIOS 菜单 */
    "swi 0\n"                 /* SoftReset */
    ::: "memory");
  for (;;) { }
}

/* 快捷菜单（模式3绘制）。音乐继续放，菜单循环照常补音频 bank。
   返回 0 = 继续使用（调用方整页重绘恢复）；选返回固件/重启则在
   保存设置与阅读续读、停音频后直接复位，不返回。
   in_reader=1 时调用方负责切回模式4并重绘阅读页。 */
static int quick_menu(int in_reader, int move_cursor) {
  static const char *items[3] = { "返回固件页", "重启播放器", "继续使用" };
  int selq = 2;   /* 默认停在继续使用，防误按 A 直接退出 */
  u16 prev = REG_KEYINPUT;
  toast_frames = 0;
  cd_sprite_hide();
  audio_topup();
  wait_vblank();
  REG_DISPCNT = 0x0403;
  REG_BGPD = C_BG;
  int dirty = 1;
  while (1) {
    *(volatile u32*)0x03007FFC = 0x03004000;
    g_frame_no++;
    audio_service_bg_ex(move_cursor, 12);
    quick_hotkey_poll();   /* 维护锁存/边沿，菜单内不重复触发 */
    u16 cur = REG_KEYINPUT;
    u16 p = prev & ~cur & 0x03FF;
    prev = cur;
    if (p & KEY_DOWN) { selq = (selq + 1) % 3; dirty = 1; }
    else if (p & KEY_UP) { selq = (selq + 2) % 3; dirty = 1; }
    else if (p & KEY_B) {
      prev_keys = REG_KEYINPUT;
      return 0;
    } else if (p & KEY_A) {
      if (selq == 2) {
        prev_keys = REG_KEYINPUT;
        return 0;
      }
      /* 保存落盘再复位：设置、阅读续读/阅读设置（书签添加时已落盘）。
         保存期间音乐继续放（save_settings 内部先补满缓冲），
         全部落盘后才停音频 DMA/中断并切映射复位。 */
      clear(C_BG);
      draw_utf8_center(70, selq == 0 ? "正在保存并返回固件页…" : "正在保存并重启播放器…", C_FG);
      /* v0.7.7：先停音频再落盘。旧版边放边存，阅读器里还要
         XIP 代码写续读，Timer1 中断/diskio 边界等待都掺在写卡
         路径里，真机看小说时选返回走不完（列表返回无此路径）。
         停音频后写卡与列表返回完全同路。 */
      audio_stop();
      if (in_reader) reader_flush_state();
      save_settings();
      f_close(&wavfile);
      system_reset(selq == 0);
    }
    if (dirty) {
      wait_vblank();
      clear(C_BG);
      fill_round_rect(50, 38, 140, 84, 4, C_PANEL);
      draw_utf8_center(46, "快捷菜单", C_ACC2);
      for (int i = 0; i < 3; i++) {
        int y = 66 + i * 16;
        if (i == selq) fill_round_rect(62, y - 2, 116, 15, 2, C_SEL);
        draw_utf8_center(y, items[i], i == selq ? C_FG : C_DIM);
      }
      draw_utf8_center(130, "上下选择 A确认 B取消", C_DIM);
      dirty = 0;
    }
    wait_vblank();
  }
}

/* v0.7.7：阅读菜单「返回固件页」回调（reader.c 调用）。与快捷
   菜单选返回同一序列：停音频→保存续读→保存设置→切映射复位。
   给看小说时第二条返回路，不依赖三键组合。 */
void music_return_firmware(void) {
  toast_frames = 0;
  cd_sprite_hide();
  wait_vblank();
  REG_DISPCNT = 0x0403;
  REG_BGPD = C_BG;
  clear(C_BG);
  draw_utf8_center(70, "正在保存并返回固件页…", C_FG);
  audio_stop();
  reader_flush_state();
  save_settings();
  f_close(&wavfile);
  system_reset(1);
}

static u32 g_last_action;
static u32 g_last_seek;
static volatile u8 seek_busy;
static u8 sleep_ready;

static u16 pressed_keys(void) {
  u16 cur = REG_KEYINPUT;
  u16 p = prev_keys & ~cur & 0x03FF;
  prev_keys = cur;
  return p;
}

/* One physical action per 7 frames.  This stops SELECT / seek storms
   from starving the audio refill and the UI. */
HOT_IWRAM static u16 next_action(void) {
  u16 p = pressed_keys();
  if (!p) return 0;
  if (g_frame_no - g_last_action < 7) return 0;
  g_last_action = g_frame_no;
  return p;
}

static int ready_banks(void) {
  int n = 0;
  for (int i = 0; i < PCM_BANKS; i++) if (bank_ready[i]) n++;
  return n;
}
static void player_loop(void);
static void list_mode(void);
static void enter_list(void);
static void reader_mode(void);   /* v0.7.0 */

static void draw_cover_dynamic(void) {
  if (!opt_art) return;
  /* 时间没变就不重画数码管：原地重涂虽然不擦除，但每 8 帧在非消隐期
     反复涂同一批段，真机上和标签闪烁是同一类问题（v0.6.23 一并消除）。
     整页重绘时封面页本身已画好时间，这里跳过不会缺字；换歌总时长
     不同会触发重画。 */
  static u32 last_sec = 0xFFFFFFFFu, last_total = 0xFFFFFFFFu;
  static signed char last_theme = -1;
  u32 sec = current_samples() / (wav.rate ? wav.rate : 1);
  u32 total = wav.samples / (wav.rate ? wav.rate : 1);
  int time_changed = (sec != last_sec || total != last_total || ui_theme != last_theme);
  if (ui_theme == 0) {
    if (time_changed) {
      draw_time_panel(168, 84);
      draw_text(168, 94, "/", C_DIM);
      draw_seg_time_bg(176, 94, total, 1, C_DIM, C_PANEL);
    }
    draw_cover_state(168, 20, C_PANEL, 0);
    draw_status(168, 106, C_PANEL, 0);
    draw_progress(168, 120, 58);
  } else {
    if (time_changed) draw_time_line(92, 143);
    draw_progress(20, 154, 200);
  }
  last_sec = sec;
  last_total = total;
  last_theme = (signed char)ui_theme;
}

static void draw_lyrics_dynamic(void) {
  u32 ms = samples_ms(current_samples());  /* v0.7.2 防乘法溢出 */
  int cur = lrc_loaded ? lrc_current(ms) : -1;
  int first = lyric_page_start(cur);
  if (first != g_lyric_page) {
    /* Page changed: only now redraw the whole five-line window. */
    draw_lyrics_lines();
  } else if (cur != g_lyric_cur && opt_lyrics && lrc_loaded && lrc_n > 0) {
    /* Same page: repaint just the old and new highlighted rows, never the
       whole 106 px block.  This is what stopped the lyric page blinking. */
    if (ui_theme) modern_lyric_row_swap(g_lyric_cur, cur, first);
    else retro_lyric_row_swap(g_lyric_cur, cur, first);
    g_lyric_cur = cur;
  }
  if (ui_theme == 0) {
    draw_time_dark(28, 122);
    draw_progress_dark(100, 143, 108);
  } else {
    draw_time_line(12, 141);
    draw_progress(80, 154, 148);
  }
}

static void draw_spec_dynamic(void) {
  draw_spec_bars();
  if (ui_theme == 0) {
    draw_time_only(190, 41);
    draw_progress(134, 106, 88);
  } else {
    draw_time_line(8, 40);
    draw_progress(8, 152, 224);
  }
}

static void update_spec(void) {
  u8 *pcm = pcm_buf[bank_playing];
  for (int i = 0; i < 12; i++) {
    u32 start = (u32)i * PCM_BLOCK / 12;
    u32 sum = 0, cnt = 0;
    for (int j = 0; j < 420; j += 12) {
      u32 idx = start + (u32)j * (PCM_BLOCK / 12) / 420;
      if (idx >= PCM_BLOCK) break;
      int v = (int8_t)pcm[idx];
      if (v < 0) v = -v;
      sum += (u32)v; cnt++;
    }
    u32 avg = cnt ? sum / cnt : 0;
    u16 target = (u16)(avg * 100 / 72);
    if (target > 100) target = 100;
    if (audio_paused) target = 0;
    if (target > spec[i]) spec[i] = (u16)((spec[i] + target * 2) / 3);
    else spec[i] = (u16)(spec[i] * 7 / 8);
    if (spec[i] > 100) spec[i] = 100;
  }
}

static void __attribute__((noinline)) enter_list(void) {
  /* v0.7.1：播放中回列表绝不能关 Timer1 中断。关了靠主循环轮询换 bank，
     画列表/读封面一慢就迟到，DMA 把当前块尾巴重放一截（实测爆音+波形
     溢出段）。没在放才关。 */
  if (audio_playing && !audio_paused) { REG_IE = IRQ_TIMER1; REG_IME = 1; }
  else REG_IE = 0;
  cd_sprite_hide();
  wait_vblank();
  /* Keep well clear of the IRQ stack at 0x03007F00. */
  __asm__ volatile("mov sp, %0" :: "r" (0x03006000));
  while (1) { list_mode(); }
}

void irq_resume(void) { while (1) { } }

HOT_IWRAM static void timer_poll(void) {
  qm_latch_poll();   /* v0.7.7：等待消隐/换 bank 期间锁存快捷键 */
  /* Only a fallback for the windows where the vector is masked (seek, pause,
     screen off).  With IE enabled the interrupt does the switch exactly on the
     sample boundary, so polling here would double-advance the ring. */
  if (REG_IE & IRQ_TIMER1) return;
  if (!(REG_IF & IRQ_TIMER1)) return;
  REG_IF = IRQ_TIMER1;
  if (!audio_playing || audio_paused) return;
  int prev = bank_playing;
  if (bank_end[prev]) {
    audio_stop();
    audio_done = 1;
    strcpy(status, "结束");
    return;
  }
  int next = (prev + 1) % PCM_BANKS;
  if (!bank_ready[next] || bank_len[next] < 4) {
    audio_stop();
    audio_done = 2;
    strcpy(status, "欠载");
    return;
  }
  bank_ready[prev] = 0;
  bank_playing = next;
  start_dma(next);
}

static int next_free_bank(void) {
  for (int k = 1; k <= PCM_BANKS; k++) {
    int b = (bank_playing + k) % PCM_BANKS;
    if (!bank_ready[b]) return b;
  }
  return -1;
}

static void player_loop(void) {
  u32 last_spec_update = 0;
  in_player = 1;
  /* v0.7.1：从列表/阅读器回来必须整页重绘并重载封面歌词。旧版只靠
     g_last_view 判断，view 没变就不重绘，播放页的时间直接涂在列表上；
     阅读器占用过的封面缓冲也必须重读。 */
  prev_keys = REG_KEYINPUT;   /* 列表里按的 A 别带进播放页变成暂停 */
  if (audio_playing && g_last_view < 0) {
    audio_topup();
    load_cover();
    if (!lrc_loaded) load_lrc();
    redraw_view_synced();
    g_last_view = view;
  }
  u8 wd_bank = 0xFF;
  u32 wd_frame = 0;
  u8 l_pending = 0, start_pending = 0, combo_latched = 0;
  u8 r_pending = 0, ra_latched = 0;
  u16 prev_qm_held = (~REG_KEYINPUT) & QM_KEYS;
  u8 sleep_cand = 0;
  u32 l_frame = 0, start_frame = 0, r_frame = 0, sleep_frame = 0;
  while (1) {
    *(volatile u32*)0x03007FFC = 0x03004000;
    g_frame_no++;
    u16 p = next_action();
    u16 held = (~REG_KEYINPUT) & 0x03FF;
    /* v0.7.6：L/R/START 边沿独立于 next_action 的 7 帧节流捕获，
       否则快速先后按键时后一键边沿被节流吞掉。 */
    u16 fresh_qm = held & QM_KEYS & ~prev_qm_held;
    prev_qm_held = held & QM_KEYS;
    int combo = (held & (KEY_START | KEY_L)) == (KEY_START | KEY_L);
    /* R + A toggles 单曲循环 / 顺序播放.  Detected from the held state so the
       two buttons can be pressed in either order, and latched so holding the
       combo does not flip it every frame. */
    int combo_ra = (held & (KEY_R | KEY_A)) == (KEY_R | KEY_A);
    timer_poll();
    /* v0.7.5：L+R+START 快捷菜单优先于息屏/切歌/暂停组合。 */
    if (quick_hotkey_poll()) {
      l_pending = start_pending = r_pending = 0;
      sleep_cand = 0;
      combo_latched = 1;
      if (screen_off) { screen_off = 0; sleep_ready = 0; screen_wake(); }
      quick_menu(0, 0);
      redraw_view_synced();
      g_last_view = view;
      prev_keys = REG_KEYINPUT;
      wait_vblank();
      continue;
    }

    /* Watchdog: if the bank never advances the DMA keeps looping the same
       half second.  Re-arm the sample timer instead of staying stuck. */
    if (audio_playing && !audio_paused) {
      if (bank_playing != wd_bank) { wd_bank = bank_playing; wd_frame = g_frame_no; }
      else if (g_frame_no - wd_frame > (u32)(PCM_BLOCK / (wav.rate ? wav.rate / 60 : 480)) * 4 + 60) {
        wd_frame = g_frame_no;
        REG_IE = IRQ_TIMER1;
        REG_IME = 1;
        REG_TM0CNT_H = 0x0080;
        REG_TM1CNT_H = 0x00C4;
      }
    } else { wd_bank = 0xFF; }

    if (audio_done && !audio_end_reported) {
      audio_end_reported = 1;
      int restarted = 0;
      /* 单曲循环：同一首从头再来。 */
      if (audio_done == 1 && opt_loop) {
        seek_to(0);
        audio_done = 0;
        audio_end_reported = 0;
        restarted = 1;
      /* 顺序播放：播完自动下一首，最后一首播完绕回第一首继续
         （v0.7.4；旧版到列表尾就停）。 */
      } else if (audio_done == 1 && ncount == 1) {
        /* 只有一首：顺序播放播完重播该首（等效循环）。 */
        seek_to(0);
        audio_done = 0;
        audio_end_reported = 0;
        restarted = 1;
      } else if (audio_done == 1 && ncount > 1) {
        /* 逐首跳过坏歌并绕回列表开头；最多试 ncount 首（含绕回后
           最后试到刚播完这首本身：其余全坏时重播它），全坏则停下，
           不死循环。player_switch 本身已绕回，手动切歌同理。 */
        for (int k = 0; k < ncount; k++) {
          player_switch(1);
          if (audio_playing) { restarted = 1; break; }
        }
        if (restarted) {
          audio_done = 0;
          audio_end_reported = 0;
        }
      }
      if (!restarted) {
        audio_stop();
        audio_playing = 0;
        strcpy(status, audio_done == 1 ? "结束" : "欠载");
        if (!screen_off) {
          redraw_view_synced();
          g_last_view = view;
        }
      }
    }

    if (screen_off) {
      /* Sleep is entered and left with START + L only.  Wait until every
         button is up after entering sleep, so the entering combo cannot
         wake the screen immediately. */
      if (!held) {
        sleep_ready = 1;
        combo_latched = 0;
      } else if (sleep_ready && combo && !combo_latched) {
        sleep_ready = 0;
        combo_latched = 1;
        screen_off = 0;
        screen_wake();
        redraw_view_synced();
        g_last_view = view;
      }
      if (audio_playing && !audio_paused) fill_step(8);
      wait_vblank();
      continue;
    }

    /* START + L is a dedicated sleep/wake combo.  Detect it before normal
       START/L actions so a combo never pauses the song or skips a track.
       v0.7.5：判定延迟一个三键窗口，期间 R 跟上则先弹快捷菜单；
       窗口内没集齐三键才息屏（须按住约 0.2 秒）。 */
    if (combo && !combo_latched) {
      if (!sleep_cand) {
        sleep_cand = 1;
        sleep_frame = g_frame_no;
        l_pending = start_pending = 0;
      } else if (g_frame_no - sleep_frame >= 18) {
        /* 息屏门限 18 帧（0.3 秒）：R 在此之后跟上时已息屏，
           快捷菜单判定在息屏分支之前，照样弹菜单并唤醒。 */
        combo_latched = 1;
        sleep_cand = 0;
        l_pending = start_pending = r_pending = 0;
        screen_off = 1;
        sleep_ready = 0;
        screen_sleep();
        wait_vblank();
        continue;
      }
    } else sleep_cand = 0;
    if (!combo) combo_latched = 0;

    if (combo_ra && !ra_latched) {
      ra_latched = 1;
      r_pending = 0;
      toggle_play_mode();
    }
    if (!combo_ra) ra_latched = 0;

    /* v0.7.0：SELECT+START 进阅读器，音乐继续放。 */
    if ((held & (KEY_SELECT | KEY_START)) == (KEY_SELECT | KEY_START)) {
      l_pending = start_pending = r_pending = 0;
      reader_mode();
      if (!lrc_loaded) load_lrc();
      load_cover();
      redraw_view_synced();
      g_last_view = view;
      prev_keys = REG_KEYINPUT;
      wait_vblank();
      continue;
    }

    if (p & KEY_B) {
      /* v0.7.0：回音乐库音乐继续放（列表里 A 同一首回播放页，
         SELECT 进阅读器，列表 B 才停音乐）。 */
      in_player = 0;
      toast_frames = 0;
      enter_list();
    }

    if (fresh_qm & KEY_L) {
      l_pending = 1;
      l_frame = g_frame_no;
    }
    if (fresh_qm & KEY_START) {
      start_pending = 1;
      start_frame = g_frame_no;
    }
    if (fresh_qm & KEY_R) { r_pending = 1; r_frame = g_frame_no; }
    /* L+R 同按是快捷菜单前置姿势：取消各自切歌待派发，等 START
       集齐弹菜单，或松开后无动作（不连切两首）。 */
    if ((held & (KEY_L | KEY_R)) == (KEY_L | KEY_R))
      l_pending = r_pending = 0;

    if (p & KEY_SELECT) {
      view = (view + 1) % VIEW_COUNT;
      redraw_view_synced();
      g_last_view = view;
    } else if (p & KEY_A) {
      if (!combo_ra) {
        if (audio_playing) set_paused(!audio_paused);
        if (view == VIEW_COVER) draw_cover_dynamic();
        else if (view == VIEW_CD) draw_cd_time_dynamic();
        else if (view == VIEW_SPEC) draw_spec_dynamic();
        else draw_lyrics_dynamic();
      }
    } else if (p & (KEY_LEFT | KEY_RIGHT)) {
      if (g_frame_no - g_last_seek >= 24 && !seek_busy) {
        g_last_seek = g_frame_no;
        seek_busy = 1;
        seek_rel((p & KEY_LEFT) ? -10 : 10);
        seek_busy = 0;
        if (view == VIEW_COVER) draw_cover_dynamic();
        else if (view == VIEW_CD) draw_cd_time_dynamic();
        else if (view == VIEW_SPEC) draw_spec_dynamic();
        else draw_lyrics_dynamic();
      }
    }

    /* L / START are held for a few frames before acting, so a quick
       START+L combo wins over "previous track" or "pause". */
    if (r_pending && (g_frame_no - r_frame > QM_WINDOW || !(held & KEY_R)) &&
        !(held & (KEY_L | KEY_START))) {
      r_pending = 0;
      if (!combo_ra) player_switch(1);
    }
    if (l_pending && (g_frame_no - l_frame > QM_WINDOW || !(held & KEY_L)) &&
        !(held & (KEY_R | KEY_START))) {
      l_pending = 0;
      player_switch(-1);
    }
    /* START 被任一肩键挡住时暂缓暂停派发（v0.7.6）：等第三键
       集齐弹菜单，或肩键/START 松开后才派发。 */
    if (start_pending &&
        (g_frame_no - start_frame > QM_WINDOW || !(held & KEY_START)) &&
        !qm_start_blocked()) {
      start_pending = 0;
      if (audio_playing) set_paused(!audio_paused);
      if (view == VIEW_COVER) draw_cover_dynamic();
      else if (view == VIEW_CD) draw_cd_time_dynamic();
      else if (view == VIEW_SPEC) draw_spec_dynamic();
      else draw_lyrics_dynamic();
    }

    /* Refill first: a rotating CD is expensive on real hardware, so the
       next PCM block must be queued before the redraw work starts. */
    if (audio_playing && !audio_paused) {
      int ahead = banks_ahead();
      if (view == VIEW_CD) {
        /* CD 页把每轮填充摊薄：缓冲富余时只填 768 B（仍高于每帧约
           546 B 的消耗），把时间还给旋转；缓冲越低填得越多，见底时
           回到 3 KiB 全力补、且旋转被门限停住。旧版每轮一口气填
           3 KiB，那几轮主循环直接超帧，盘面就一顿一顿。 */
        fill_step(ahead >= 4 ? 2 : (ahead == 3 ? 3 : (ahead == 2 ? 4 : (ahead == 1 ? 8 : 12))));
      } else {
        fill_step(ahead <= 3 ? 12 : (ahead <= 4 ? 8 : 4));
      }
    }
    if (toast_frames) {
      toast_frames--;
      if (!toast_frames) toast_restore();
    }
    ui_tick++;
    if (g_last_view != view) {
      redraw_view_synced();
      g_last_view = view;
    } else if (view == VIEW_CD) {
      if ((ui_tick & 15) == 0) draw_cd_time_dynamic();
      /* 15 fps: rotate only the disc pixels, never the whole page. */
      if (audio_playing && !audio_paused) draw_cd_spin_timed();
    } else if (view == VIEW_SPEC) {
      if ((ui_tick & 7) == 0) {
        update_spec();
        draw_spec_dynamic();
        last_spec_update = g_frame_no;
      }
    } else if (view == VIEW_COVER) {
      if ((ui_tick & 7) == 0) draw_cover_dynamic();
    } else if (view == VIEW_LYRICS) {
      if ((ui_tick & 7) == 0) draw_lyrics_dynamic();
    }
    (void)last_spec_update;
    wait_vblank();
  }
  audio_stop();
  f_close(&wavfile);
  pcm_preload_valid = 0;
  pcm_preload_sel = -1;
  strcpy(status, audio_done == 1 ? "结束" : (audio_done == 2 ? "欠载" : "就绪"));
}


/* ---- v0.7.0 阅读器模式（模式4双缓冲，音乐后台继续） ---- */
u8 lang_id = 1;                          /* 阅读器界面语言：简体中文 */
void *font_base_addr = (void*)0x08060000; /* 阅读器字库包 ROM 地址（构建脚本固定布局） */
static t_reader_state rd_state;

static u16 rd_mix(u16 a, u16 b, unsigned w) {
  unsigned r  = (((a & 31) * (64 - w)) + ((b & 31) * w)) >> 6;
  unsigned g  = ((((a >> 5) & 31) * (64 - w)) + (((b >> 5) & 31) * w)) >> 6;
  unsigned bl = ((((a >> 10) & 31) * (64 - w)) + (((b >> 10) & 31) * w)) >> 6;
  return (u16)(r | (g << 5) | (bl << 10));
}
static void reader_palette_setup(void) {
  volatile u16 *pal = (volatile u16*)0x05000000;
  for (int i = 0; i < 256; i++) pal[i] = 0;
  /* 与固件/独立版阅读器主题0一致：顶栏色 + 粉色强调线。 */
  pal[11]  = rd_mix(0x7FBA, 0x0000, 18);  /* BAR_DARK */
  pal[8]   = 0x4D7F;                     /* AC_COLOR 粉 */
  pal[250] = 0x7FFF;
  pal[251] = 0x0000;
  pal[252] = 0x6B5A;
  pal[253] = pal[11];
  pal[254] = pal[8];
  pal[255] = 0x7FFF;
}

/* 阅读器按键连发（与独立版 main.c 一致：A/B/方向可连发）。 */
static u32 rd_poll_prev, rd_poll_rep_time[10];
static u8 rd_poll_rep_cnt[10];
/* v0.7.1：进阅读器时把当前按住的键记为已按下。否则播放页按住
   SELECT+START 进来、松手慢一点，会被当成新按的暂停组合键。 */
static void reader_keypress_poll_reset(void) {
  rd_poll_prev = (~REG_KEYINPUT) & 0x03FF;
  for (int i = 0; i < 10; i++) { rd_poll_rep_time[i] = 0; rd_poll_rep_cnt[i] = 0; }
}
static u16 reader_keypress_poll(u32 now_ms) {
  u32 prev = rd_poll_prev;
  u32 *rep_time = rd_poll_rep_time;
  u8 *rep_cnt = rd_poll_rep_cnt;
  u32 ck = ((~REG_KEYINPUT) & 0x03FF);
  u32 mk = 0;
  for (unsigned i = 0; i < 10; i++) {
    u32 bit = 1u << i;
    if (ck & bit) {
      if (!(prev & bit)) {
        rep_time[i] = now_ms + 300;
        rep_cnt[i] = 0;
        mk |= bit;
      } else if ((bit & 0x00F0) && now_ms > rep_time[i]) {  /* v0.7.2 只方向键连发：A/B连发会跨模式串扰(按住A开书->进菜单->执行菜单项) */
        if (rep_cnt[i] > 5) rep_time[i] = now_ms + 64;
        else { rep_time[i] = now_ms + 110; rep_cnt[i]++; }
        mk |= bit;
      }
    } else {
      rep_time[i] = 0;
    }
  }
  rd_poll_prev = ck;
  return (u16)mk;
}

static void reader_mode(void) {
  audio_topup();   /* 进阅读器要清 VRAM/扫书架/首绘，先补满缓冲 */
  if (!audio_playing) cancel_preload();
  cover_cache_valid = 0;      /* 阅读器缓冲叠在封面缓冲上，回来重载封面 */
  cover_cache_sel = -1;
  cover_loaded = 0;           /* 缓冲已被阅读器占用，别再当封面画 */
  if (audio_playing && !audio_paused) { REG_IE = IRQ_TIMER1; REG_IME = 1; }
  cd_sprite_hide();
  cd_rot_pending = 0;
  toast_frames = 0;
  bool slow0 = slowsd;
  slowsd = true;              /* 阅读器写卡走慢镜像（与固件一致），读不受影响 */

  wait_vblank();
  REG_DISPCNT = 0x0080;
  for (int i = 0; i < 0xC000; i++) VRAM[i] = 0;
  reader_palette_setup();
  u8 framen = 1;
  REG_DISPCNT = 0x4 | 0x1400 | 0x40;   /* 模式4，与独立版一致 */

  if (!reader_open_state(&rd_state)) reader_open();

  reader_keypress_poll_reset();
  u32 now_ms = 0;
  u16 held0 = (~REG_KEYINPUT) & 0x03FF;
  u8 lr_latched = ((held0 & (KEY_L | KEY_R)) == (KEY_L | KEY_R));
  u8 ss_latched = ((held0 & (KEY_START | KEY_SELECT)) == (KEY_START | KEY_SELECT));
  /* 组合键防误触：记录最近一次单独派发的 L/R/START/SELECT 与时刻。
     第二个键在 180ms 内跟上才算组合（并撤销第一键的单独动作）；
     按住一个键很久再碰另一个，只当两个单键，不触发切歌/暂停。 */
  u16 last_single = 0;
  u32 last_single_ms = 0;
  /* v0.7.5：L/R/START 先缓冲一个三键窗口再派发。窗口内三键集齐
     弹快捷菜单（不误触发下一首/±10页/书签）；没集齐则在松开或
     窗口到期时原样派发给下面的组合/单键逻辑。 */
  u16 rd_buf_keys = 0;
  u32 rd_buf_frame = 0;
  int dirty = 1;
  u32 last_render_frame = g_frame_no;
  int last_play_idx = play_idx;
  u8 last_paused = audio_paused;
  while (reader_active()) {
    *(volatile u32*)0x03007FFC = 0x03004000;
    g_frame_no++;
    audio_service_bg_ex(1, 40);
    u16 k = reader_keypress_poll(now_ms);
    u16 held = (~REG_KEYINPUT) & 0x03FF;
    if (quick_hotkey_poll()) {
      rd_buf_keys = 0;
      quick_menu(1, 1);
      /* 菜单是模式3绘制，回来恢复模式4双缓冲并整页重绘阅读页。 */
      wait_vblank();
      REG_DISPCNT = 0x0080;
      for (int i = 0; i < 0xC000; i++) VRAM[i] = 0;
      reader_palette_setup();
      REG_DISPCNT = 0x4 | 0x1400 | 0x40;
      reader_keypress_poll_reset();
      lr_latched = ((held & (KEY_L | KEY_R)) == (KEY_L | KEY_R));
      ss_latched = ((held & (KEY_START | KEY_SELECT)) == (KEY_START | KEY_SELECT));
      last_single = 0;
      dirty = 1;
      k = 0;
      held = (~REG_KEYINPUT) & 0x03FF;
    } else {
      u16 fresh_qm = k & QM_KEYS;
      if (fresh_qm) {
        /* SELECT 已按住（或刚按）且 START 在其中：是暂停组合，
           不缓冲，立刻连同已缓冲键一起派发。SELECT 先按、START
           在 180ms 内跟上同理（下面的 ss 逻辑会撤销全屏）。 */
        int pause_combo = (held & KEY_SELECT) &&
                          ((fresh_qm | rd_buf_keys) & KEY_START);
        int sel_recent = (fresh_qm & KEY_START) &&
                         last_single == KEY_SELECT &&
                         (now_ms - last_single_ms <= 180);
        if (sel_recent && !pause_combo) {
          /* SELECT 已松开、START 在窗口内跟上：电平组合判定看不到
             两键同按，这里直接暂停并撤销刚切的全屏。 */
          reader_keypress(KEY_SELECT);
          music_toggle();
          dirty = 1;
          k &= ~KEY_START;
          ss_latched = 1;
        } else if (pause_combo) {
          k |= rd_buf_keys;
          rd_buf_keys = 0;
        } else {
          if (!rd_buf_keys) rd_buf_frame = g_frame_no;
          rd_buf_keys |= fresh_qm;
          k &= ~QM_KEYS;
        }
      }
      /* v0.7.6：缓冲里有 START 且 L/R 任一按住时不派发书签，
         等第三键集齐弹菜单，或肩键/START 松开；L+R 双键缓冲
         在两键都还按住时也不派发下一首（等 START 或松开一键
         才执行），否则先按住 L+R 一秒再按 START 会先切歌。 */
      int rd_qm_blocked =
          ((rd_buf_keys & KEY_START) && qm_start_blocked() &&
           !(held & KEY_SELECT) && !(k & KEY_SELECT)) ||
          (rd_buf_keys == (KEY_L | KEY_R) &&
           (held & (KEY_L | KEY_R)) == (KEY_L | KEY_R) &&
           !(k & KEY_SELECT));
      if (rd_buf_keys && !rd_qm_blocked &&
          (g_frame_no - rd_buf_frame > QM_WINDOW ||
           (rd_buf_keys & ~held) || (k & KEY_SELECT))) {
        /* 缓冲里已集齐的双键组合在这里直接执行：松开触发派发时
           两键可能已不在 held 里，下面的电平组合判定会漏掉
           （L+R 点按会变成 ±10 页而不是下一首）。 */
        if ((rd_buf_keys & (KEY_L | KEY_R)) == (KEY_L | KEY_R) &&
            !(rd_buf_keys & KEY_START)) {
          audio_topup();
          music_next();
          dirty = 1;
          rd_buf_keys &= ~(KEY_L | KEY_R);
          lr_latched = 1;
        }
        if ((rd_buf_keys & KEY_START) &&
            ((held & KEY_SELECT) || (k & KEY_SELECT) ||
             (last_single == KEY_SELECT &&
              now_ms - last_single_ms <= 180))) {
          if (last_single == KEY_SELECT &&
              now_ms - last_single_ms <= 180 && !(k & KEY_SELECT))
            reader_keypress(KEY_SELECT);   /* 撤掉刚切的全屏 */
          music_toggle();
          dirty = 1;
          rd_buf_keys &= ~KEY_START;
          k &= ~KEY_SELECT;
          ss_latched = 1;
        }
        k |= rd_buf_keys;
        rd_buf_keys = 0;
      }
    }
    /* 组合键：L+R 下一首，START+SELECT 暂停/继续（同时按）。
       v0.7.1 防误触：两键须在 180ms 内先后按下（或同一拍按下）才算
       组合；第一键已单独生效的先撤销（L/R 互撤 ±10 页，SELECT 再按
       一次撤全屏，START 的书签保留无害）。按住单键超过窗口再碰另一
       键，只当单键处理。 */
    if ((held & (KEY_L | KEY_R)) == (KEY_L | KEY_R)) {
      if (!lr_latched && (k & (KEY_L | KEY_R))) {
        int both_fresh = ((k & (KEY_L | KEY_R)) == (KEY_L | KEY_R));
        int in_window = (last_single & (KEY_L | KEY_R)) &&
                        (now_ms - last_single_ms <= 180);
        if (both_fresh || in_window) {
          if (in_window && !both_fresh)
            reader_keypress(last_single == KEY_L ? KEY_R : KEY_L);
          lr_latched = 1;
          audio_topup();
          music_next();
          dirty = 1;
          k &= ~(KEY_L | KEY_R);
        }
      } else if (lr_latched) {
        k &= ~(KEY_L | KEY_R);
      }
    } else lr_latched = 0;
    if ((held & (KEY_START | KEY_SELECT)) == (KEY_START | KEY_SELECT)) {
      if (!ss_latched && (k & (KEY_START | KEY_SELECT))) {
        int both_fresh = ((k & (KEY_START | KEY_SELECT)) == (KEY_START | KEY_SELECT));
        int in_window = (last_single & (KEY_START | KEY_SELECT)) &&
                        (now_ms - last_single_ms <= 180);
        if (both_fresh || in_window) {
          if (in_window && !both_fresh && last_single == KEY_SELECT)
            reader_keypress(KEY_SELECT);   /* 撤掉刚切的全屏 */
          ss_latched = 1;
          music_toggle();
          dirty = 1;
          k &= ~(KEY_START | KEY_SELECT);
        }
      } else if (ss_latched) {
        k &= ~(KEY_START | KEY_SELECT);
      }
    } else ss_latched = 0;
    if (k) {
      u16 single = k & (KEY_L | KEY_R | KEY_START | KEY_SELECT);
      if (single && !(single & (single - 1))) {
        last_single = single;
        last_single_ms = now_ms;
      }
      /* 翻页排版/跳10%/切编码/书签写卡都是重操作：先把音频缓冲补满，
         操作期间靠已缓冲的 PCM + Timer1 中断换块，不断音。 */
      audio_topup();
      reader_keypress(k);
      audio_service_bg_ex(1, 40);
      dirty = 1;
    }
    if (play_idx != last_play_idx || audio_paused != last_paused) {
      last_play_idx = play_idx;
      last_paused = audio_paused;
      dirty = 1;
    }
    /* 阅读器代码在 ROM 里执行，全屏重绘一帧要好几个视频帧；静止页面
       没必要 60fps 重绘，否则音频补给被拖垮出现重复段。只在按键/
       音乐状态变化/提示消息期间重绘，另每 30 帧刷一次状态条。 */
    if (dirty || (g_frame_no % 30) == 0) {
      audio_topup();   /* 全屏重绘最耗时，绘前先把缓冲补到最深 */
      reader_render((volatile u8*)(0x06000000 + 0xA000 * framen),
                    g_frame_no - last_render_frame);
      last_render_frame = g_frame_no;
      dirty = 0;
      audio_service_bg_ex(1, 40);   /* v0.7.2 渲染耗时后立刻补 bank */
      while (REG_VCOUNT < 160) { timer_poll(); }
      REG_DISPCNT = (REG_DISPCNT & ~0x10) | (framen << 4);
      framen ^= 1;
      while (REG_VCOUNT >= 160) { timer_poll(); }
    } else {
      wait_vblank();
    }
    now_ms += 17;
  }
  reader_export_state(&rd_state);
  g_last_view = -1;   /* 回播放页须整页重绘（见 player_loop 入口） */
  audio_topup();   /* 回播放器/列表重绘前同样补满 */

  slowsd = slow0;
  /* v0.7.2：退出时还按着 SELECT+START/R+A/START+L 的话，播放页的
     电平组合检测会立刻再触发（又进阅读器/误切循环/息屏）。
     等组合键松开再返回，期间继续补音频。 */
  for (int guard = 0; guard < 600; guard++) {
    u16 held = (~REG_KEYINPUT) & 0x03FF;
    if (!(held & (KEY_SELECT | KEY_START | KEY_R | KEY_L))) break;
    audio_service_bg_ex(1, 40);
    wait_vblank();
  }
  wait_vblank();
  REG_DISPCNT = 0x0403;       /* 回模式3 */
  REG_BGPD = C_BG;
  cd_sprite_hide();
  cd_rot_pending = 0;
  toast_frames = 0;
  prev_keys = REG_KEYINPUT;
}

static void settings_mode(void) {
  int ss = 0;
  prev_keys = REG_KEYINPUT;
  draw_settings(ss);
  while (1) {
    *(volatile u32*)0x03007FFC = 0x03004000;
    g_frame_no++;
    audio_service_bg(0);
    if (quick_hotkey_poll()) {
      quick_menu(0, 0);
      draw_settings(ss);
      prev_keys = REG_KEYINPUT;
      wait_vblank();
      continue;
    }
    u16 p = next_action();
    if (p & KEY_DOWN) {
      int old = ss;
      ss = (ss + 1) % SETTING_ROWS;
      wait_vblank();
      draw_setting_row(old, 0);
      draw_setting_row(ss, 1);
    } else if (p & KEY_UP) {
      int old = ss;
      ss = (ss + SETTING_ROWS - 1) % SETTING_ROWS;
      wait_vblank();
      draw_setting_row(old, 0);
      draw_setting_row(ss, 1);
    } else if (p & KEY_A) {
      if (ss == 0) opt_hints = !opt_hints;
      else if (ss == 1) opt_lyrics = !opt_lyrics;
      else if (ss == 2) opt_art = !opt_art;
      else if (ss == 4) opt_loop = !opt_loop;
      else if (ss == 5) { vol_level = (u8)((vol_level + 1) % 3); apply_volume(); }
      else if (ss == 6) { opt_hifi = opt_hifi ? 0 : 1; cancel_preload(); }
      else {
        ui_theme = !ui_theme; apply_theme(ui_theme);
        /* v0.7.2：复古9行->现代8行时光标可能落在可见区外 */
        if (sel >= top + list_rows) top = sel - list_rows + 1;
        if (top < 0) top = 0;
      }
      save_settings();
      wait_vblank();
      if (ss == 3) {
        draw_settings(ss);            /* 换主题要整页重画 */
      } else {
        draw_settings_header();       /* 只更新右上角的保存状态 */
        draw_setting_row(ss, 1);
      }
    } else if (p & KEY_SELECT) {
      save_settings();               /* 手重存：卡刚插好 / 刚放开写保护时用 */
      wait_vblank();
      draw_settings_header();
    } else if (p & KEY_B) {
      break;
    }
    wait_vblank();
  }
}

static void list_mode(void) {
  u8 ra_latched = 0;
  u8 start_pending = 0;
  u32 start_frame = 0;
  u16 prev_qm_held = (~REG_KEYINPUT) & QM_KEYS;
  g_last_view = -1;   /* 列表画面已覆盖播放页，回播放页须整页重绘 */
  draw_ui();
  prev_keys = REG_KEYINPUT;
  preload_key_hit = 0;
  while (1) {
    *(volatile u32*)0x03007FFC = 0x03004000;
    g_frame_no++;
    audio_service_bg(0);
    u16 p = preload_key_hit;
    if (p) { preload_key_hit = 0; prev_keys = REG_KEYINPUT; }
    else p = next_action();
    /* R + A toggles 单曲循环 / 顺序播放 on the list page too, so the mode can
       be flipped without starting a song.  The A press that fires the combo
       is swallowed, otherwise the highlighted track would start playing. */
    u16 held = (~REG_KEYINPUT) & 0x03FF;
    /* v0.7.5：L+R+START 快捷菜单（START 进设置延迟一个窗口判定，
       三键集齐先弹菜单，不误进设置页）。 */
    if (quick_hotkey_poll()) {
      start_pending = 0;
      quick_menu(0, 0);
      prev_keys = REG_KEYINPUT;
      draw_ui();
      wait_vblank();
      continue;
    }
    /* v0.7.6：START 边沿独立捕获（不受 7 帧节流吞边沿），
       先记待派发；L/R 任一按住时绝不抢跑进设置。 */
    if ((held & KEY_START) && !(prev_qm_held & KEY_START)) {
      start_pending = 1;
      start_frame = g_frame_no;
    }
    prev_qm_held = held & QM_KEYS;
    int combo_ra = (held & (KEY_R | KEY_A)) == (KEY_R | KEY_A);
    if (combo_ra && !ra_latched) {
      ra_latched = 1;
      toggle_play_mode();
      p = 0;
    }
    if (!combo_ra) ra_latched = 0;
    if (toast_frames) {
      toast_frames--;
      if (!toast_frames) toast_restore();
    }
    if (p & KEY_DOWN) {
      int before = sel, btop = top;
      if (sel + 1 < ncount) sel++;
      if (sel >= top + list_rows) top++;
      cancel_preload();
      cover_cache_valid = 0; cover_cache_sel = -1;
      if (sel != before) {
        if (top == btop) list_repaint_rows(before, sel);
        else draw_ui();
      }
    } else if (p & KEY_UP) {
      int before = sel, btop = top;
      if (sel > 0) sel--;
      if (sel < top) top--;
      cancel_preload();
      cover_cache_valid = 0; cover_cache_sel = -1;
      if (sel != before) {
        if (top == btop) list_repaint_rows(before, sel);
        else draw_ui();
      }
    } else if (p & (KEY_LEFT | KEY_RIGHT)) {
      /* 左右整页跳（R 键留给 R+A 组合，不冲突） */
      if (ncount) {
        int before = sel;
        sel += (p & KEY_RIGHT) ? list_rows : -list_rows;
        if (sel < 0) sel = 0;
        if (sel >= ncount) sel = ncount - 1;
        top = sel - (sel % list_rows);
        if (top + list_rows > ncount && ncount > list_rows) top = ncount - list_rows;
        if (top < 0) top = 0;
        if (sel != before) {
          cancel_preload();
          cover_cache_valid = 0; cover_cache_sel = -1;
          draw_ui();
        }
      }
    } else if (p & KEY_SELECT) {
      /* v0.7.0：进阅读器（有音乐在放就边听边看）。 */
      reader_mode();
      prev_keys = REG_KEYINPUT;
      draw_ui();
    } else if (p & KEY_A) {
      if (ncount) {
        if (is_mp3(song_file_name(sel))) {
          strcpy(status, "MP3 不支持，请用 WAV");
          draw_ui();
        } else if (sel == play_idx && audio_playing) {
          player_loop();
          draw_ui();
        } else {
          if (audio_playing) { audio_stop(); f_close(&wavfile); play_idx = -1; }
          player_play();
          if (audio_playing || audio_done) player_loop();
          draw_ui();
        }
      }
    } else if (p & KEY_B) {
      if (audio_playing) {
        /* 列表 B 停音乐（播放页 B 只是回列表继续放）。 */
        audio_stop();
        f_close(&wavfile);
        play_idx = -1;
        strcpy(status, "就绪");
        draw_ui();
      } else {
        cancel_preload();
        break;
      }
    }
    if (start_pending &&
        (g_frame_no - start_frame > QM_WINDOW || !(held & KEY_START)) &&
        !qm_start_blocked()) {
      start_pending = 0;
      cancel_preload();
      preload_key_hit = 0;
      settings_mode();
      preload_key_hit = 0;
      prev_keys = REG_KEYINPUT;
      draw_ui();
    }
    /* Idle prefetch: read the first PCM bank while the list is sitting still.
       Pressing A then starts DMA immediately instead of waiting for the card. */
    if (!p && !audio_playing && ncount && !is_mp3(song_file_name(sel)) &&
        (REG_KEYINPUT & 0x03FF) == 0x03FF &&
        pcm_preload_sel != sel &&
        (g_frame_no < 6 || (g_frame_no - g_last_action) > 20)) {
      preload_first_bank();
    }
    wait_vblank();
  }
}

extern u8 __iwram_hot_start[], __iwram_hot_end[], __iwram_hot_lma[];
int main(void) {
  /* 热代码（CD 旋转/音频填充/SD 读扇区）拷进 IWRAM 再用，见 HOT_IWRAM。 */
  memcpy(__iwram_hot_start, __iwram_hot_lma,
         (u32)(__iwram_hot_end - __iwram_hot_start));
  apply_theme(0);
  REG_DISPCNT = 0x0403;
  REG_IME = 0;
  oam_init();
  clear(C_BG);
  REG_WAITCNT = 0x40c0;
  irq_install();
  set_supercard_mode(MAPPED_SDRAM, true, true);
  unsigned e = sdcard_init(&card);
  if (e) {
    status[0] = 'E'; status[1] = '0' + e / 10; status[2] = '0' + e % 10; status[3] = 0;
    draw_ui();
    while (1) { wait_vblank(); }
  }
  if (f_mount(&fs, "0:", 1) != FR_OK) {
    strcpy(status, "挂载失败");
    draw_ui();
    while (1) { }
  }
  load_settings();
  apply_volume();          /* 按保存的音量档位建好增益表，再开始读歌曲 */
  scan_songs();
  while (1) { list_mode(); }
  return 0;
}
