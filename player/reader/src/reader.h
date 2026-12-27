#ifndef _READER_H_
#define _READER_H_

#include <stdint.h>
#include <stdbool.h>

// True while the reader owns the screen (menu rendering is bypassed).
bool reader_active(void);
// Opens the reader (called from the tools menu).
void reader_open(void);
// Opens one specific .txt file directly (called from the ROM/file browser).
// Returns false if the file could not be opened.
bool reader_open_path(const char *path);
// Key input while the reader is active.
void reader_keypress(unsigned newkeys);
// Renders one frame into the passed (back) framebuffer.
void reader_render(volatile uint8_t *frame, unsigned fcnt);
// Label shown in the tools list.

/* v0.7.0 合并版：阅读会话状态导出/恢复。阅读器缓冲与播放器封面缓冲
   分时复用同一块 EWRAM，退出阅读后状态可能被封面覆盖，所以退出前
   把目录/书/页位置导出到播放器侧保存，再进阅读时按此恢复。 */
typedef struct {
  uint8_t  valid;
  uint8_t  mode;        /* 0 = 书架, 1 = 阅读 */
  uint16_t ent_sel;
  uint32_t page_off;
  char     dir[300];
  char     file[300];
} t_reader_state;
bool reader_msg_active(void);
/* v0.7.5：返回固件/重启前落盘续读位置与阅读设置（书签添加时已落盘）。 */
void reader_flush_state(void);
void reader_export_state(t_reader_state *st);
bool reader_open_state(const t_reader_state *st);

#endif
