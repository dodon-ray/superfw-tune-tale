/*-----------------------------------------------------------------------*/
/* Low level disk I/O module SKELETON for FatFs     (C)ChaN, 2019        */
/*-----------------------------------------------------------------------*/
/* If a working storage control module is available, it should be        */
/* attached to the FatFs via a glue function rather than modifying it.   */
/* This is an example of glue functions to attach various exsisting      */
/* storage control modules to the FatFs module with a defined API.       */
/*-----------------------------------------------------------------------*/

#include "ff.h"			/* Obtains integer types */
#include "diskio.h"		/* Declarations of disk functions */

#include "supercard_driver.h"


/* v0.7.2 bank 边界对齐：扇区传输期间 IE 被屏蔽，若 Timer1 换 bank
   边界落进屏蔽窗，中断迟到会让 DMA 重放旧 bank 头部（零断口/爆音
   的根源）。进扇区前若距边界不足一个窗口量级，先等边界中断跑完。
   TM1 是级联计数器，CNT_L 可读，距溢出 = 65536 - CNT_L 个采样。 */
static void wait_bank_boundary(void) {
  volatile unsigned short *ie = (volatile unsigned short*)0x04000200;
  volatile unsigned short *tm1cnt = (volatile unsigned short*)0x04000104;
  volatile unsigned short *tm1ctl = (volatile unsigned short*)0x04000106;
  if (!(*ie & 0x0010)) return;          /* 换 bank 中断没开，不用等 */
  if (!(*tm1ctl & 0x0080)) return;      /* Timer1 没跑 */
  unsigned short c = *tm1cnt;
  unsigned dist = 65536u - c;
  if (dist > 192) return;               /* 窗口约46采样读/写更长，192足够 */
  /* 等计数回绕（边界已过、中断已处理），带超时防死等 */
  for (unsigned spin = 0; spin < 200000; spin++) {
    if (*tm1cnt < c) break;
  }
}

DSTATUS disk_status (BYTE pdrv) {
  return 0;
}

DSTATUS disk_initialize (BYTE pdrv) {
  return 0;
}


/*-----------------------------------------------------------------------*/
/* Read Sector(s)                                                        */
/*-----------------------------------------------------------------------*/

DRESULT disk_read (
	BYTE pdrv,		/* Physical drive nmuber to identify the drive */
	BYTE *buff,		/* Data buffer to store read data */
	LBA_t sector,	/* Start sector in LBA */
	UINT count		/* Number of sectors to read */
)
{
  unsigned err = 0;
  /* A SuperCard SPI sector transfer is timing critical.  Mask the sample
     timer only for the individual 512-byte sector, then let any pending
     bank-boundary IRQ run before the next sector. */
  for (UINT i = 0; i < count; i++) {
    wait_bank_boundary();
    unsigned short ie = *(volatile unsigned short*)0x04000200;
    *(volatile unsigned short*)0x04000200 = 0;
    err |= sdcard_read_blocks(buff + i * 512, sector + i, 1);
    *(volatile unsigned short*)0x04000200 = ie;
    if (err) break;
  }
  return err ? RES_ERROR : RES_OK;
}


/*-----------------------------------------------------------------------*/
/* Write Sector(s)                                                       */
/*-----------------------------------------------------------------------*/

#if FF_FS_READONLY == 0

DRESULT disk_write (
	BYTE pdrv,			/* Physical drive nmuber to identify the drive */
	const BYTE *buff,	/* Data to be written */
	LBA_t sector,		/* Start sector in LBA */
	UINT count			/* Number of sectors to write */
)
{
  /* 与 disk_read 对齐：逐扇区屏蔽采样定时器中断。写扇区同样是时序敏感的
     位敲打，播放中 R+A 保存时 Timer1 中断插进来会打乱时钟（v0.6.23）。
     逐扇区而非整段屏蔽，块边界中断最多推迟一个扇区的时间。 */
  unsigned err = 0;
  for (UINT i = 0; i < count; i++) {
    wait_bank_boundary();
    unsigned short ie = *(volatile unsigned short*)0x04000200;
    *(volatile unsigned short*)0x04000200 = 0;
    err |= sdcard_write_blocks(buff + i * 512, sector + i, 1);
    *(volatile unsigned short*)0x04000200 = ie;
    if (err) break;
  }
  return err ? RES_ERROR : RES_OK;
}

#endif

DRESULT disk_ioctl (
	BYTE pdrv,		/* Physical drive nmuber (0..) */
	BYTE cmd,		/* Control code */
	void *buff		/* Buffer to send/receive control data */
)
{
  switch (cmd) {
  case CTRL_SYNC:
  case CTRL_TRIM:
  default:
    return 0;
  case GET_SECTOR_SIZE:
    *(WORD*)buff = 512;
    return 0;
  case GET_SECTOR_COUNT:
    // This is only used to create a new filesystem really!
    return 0;
  };
}

