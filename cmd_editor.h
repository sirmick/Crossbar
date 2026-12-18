#ifndef _CMD_EDITOR_H_
#define _CMD_EDITOR_H_

#include <stdint.h>

void cmd_editor_init(void) __banked;
void cmd_edit(void) __banked;

/* The console's line (console.md): complete when con_line_ready; cli copies it */
extern __xdata uint8_t con_line[];
extern __xdata uint8_t con_line_ready;

#ifdef OM_RESOURCE
extern __xdata uint8_t cursor, cmd_line_len, con_tab;
#define OM_TAB_MORE 2
#define OM_TAB_NEW 3
uint8_t om_tab(uint8_t arg) __banked;
#endif

#endif
