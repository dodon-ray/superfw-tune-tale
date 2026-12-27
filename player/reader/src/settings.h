#ifndef _SETTINGS_H_
#define _SETTINGS_H_

/*
 * Standalone TXT reader: the firmware's settings module is not linked in, so
 * only the UI language selector is provided (defined in main.c, 1 = 简体中文).
 */
#include <stdint.h>

extern uint8_t lang_id;

#endif