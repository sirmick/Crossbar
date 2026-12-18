#include "cmd_parser.h"
#include "cmd_editor.h"
#include "con_ring.h"
#include "machine.h"


/* The console's own line buffer: the editor edits it, cli copies a complete
 * line into cmd_buffer (console.md: two input buffers, one parser) */
__xdata uint8_t con_line[CMD_BUF_SIZE];
__xdata uint8_t con_line_ready;	/* a complete line waits for cli */
// Properties of currently edited command line in con_line[CMD_BUF_SIZE]
__xdata uint8_t cursor;
__xdata uint8_t cmd_line_len;
#ifdef OM_RESOURCE
__xdata uint8_t con_tab;  /* 1 after no match, OM_TAB_MORE while listing */
#endif
static __xdata uint8_t c, i;
static __xdata uint8_t esc_st, esc_p;	/* 1 after ESC, 2 in ESC [; its first parameter byte, 0xff: more */

/* ESC [ C, ESC [ D and ESC [ 3 ~ */
#define K_RIGHT	0x82
#define K_LEFT	0x83
#define K_DEL	0x84

void cmd_editor_init(void) __banked
{
	con_rx_tail = con_rx_head; // Drop what was typed during the boot
	cursor = 0;
	cmd_line_len = 0;
	con_line_ready = 0;
#ifdef OM_RESOURCE
	con_tab = 0;
#endif
	esc_st = 0;
}

/* Input may contain secrets. Echo line bytes only to the terminal,
 * including redraw and cursor movement.
 * The line from the cursor on, and a space over a deleted character; the
 * terminal's cursor back where it was (BS works like cursor-left) */
static void redraw(void)
{
	for (i = cursor; i < cmd_line_len; i++)
		write_char_no_syslog(con_line[i]);
	write_char(' ');
	for (i = cursor; i <= cmd_line_len; i++)
		write_char('\010');
}

static void del(void)			/* the character at the cursor */
{
	if (cursor < cmd_line_len) {
		cmd_line_len--;
		for (i = cursor; i < cmd_line_len; i++)
			con_line[i] = con_line[i + 1];
		redraw();
	}
}

/*
 * Allows editing the current command line held in con_line[CMD_BUF_SIZE] by
 * identifying new characters typed or up to 4-byte escape sequences in the
 * console RX ring con_rx_buf[CON_RX_SIZE] (con_ring.h), which the serial ISR
 * fills; con_rx_tail is the editor's read position (8 bits: it wraps by
 * itself).
 * Upon detecting new characters or escape sequences, the con_line and the
 * representation of the command line in the terminal are updated.
 * To debug, the easist is to interpose a tty-interceptor between the physical
 * serial device and a logical one created by interceptty:
 * sudo interceptty -s 'ispeed 115200 ospeed 115200' /dev/ttyUSB0 /dev/tmpS
 * picocom -b 115200 /dev/tmpS
 */
void cmd_edit(void) __banked
{
	/* While a line waits for cli, nothing more is read: typing or a paste
	 * stays in the RX ring instead of overwriting the pending line (U2) */
	while (!con_line_ready) {
#ifdef OM_RESOURCE
		if (con_tab >= OM_TAB_MORE) {
			con_tab = om_tab(con_tab);
			if (con_tab == OM_TAB_MORE)
				return;
			continue;
		}
#endif
		if (con_rx_tail == con_rx_head)
			return;
		c = con_rx_buf[con_rx_tail++];
		/* ESC [, parameter bytes, a final byte (0x40-0x7e): a byte a pass,
		 * so a sequence split across steps waits for nothing. Only C-D
		 * (any parameters: Ctrl-arrows too) and 3~ are keys; ESC and
		 * anything but '[' is the byte as typed (Alt-x: x) */
		if (esc_st == 1) {
			esc_st = 0;
			if (c == '[') {
				esc_st = 2;
				continue;
			}
		} else if (esc_st == 2) {
			if (c >= 0x20 && c < 0x40) {	/* parameter, intermediate */
				esc_p = esc_p ? 0xff : c;
				continue;
			}
			esc_st = 0;
			if (c >= 0x40 && c <= 0x7e) {
				if (c >= 'C' && c <= 'D')
					c += K_RIGHT - 'C';
				else if (c == '~' && esc_p == '3')
					c = K_DEL;
				else
					c = 0;		/* another key's: dropped */
			}
		}
#ifdef OM_RESOURCE
		if (c == '\t') {
			con_tab += OM_TAB_NEW;
			continue;
		}
		con_tab = 0;
#endif
		if (c == '\033') {
			esc_st = 1;
			esc_p = 0;
			continue;
		}
		switch (c) {
		case K_LEFT:
			if (cursor) {
				write_char('\010');
				cursor--;
			}
			break;
		case K_RIGHT:
			if (cursor < cmd_line_len)
				write_char_no_syslog(con_line[cursor++]);
			break;
		case 127:			/* Backspace: DEL or BS/^H */
		case 8:
			if (!cursor)
				break;
			write_char('\010');
			cursor--;
			/* fall through */
		case K_DEL:
			del();
			break;
		case '\n':
		case '\r':
			write_char('\n');
			con_line[cmd_line_len] = NUL;
			// The line, even an empty one, goes to cli, which prints the prompt
			con_line_ready = 1;
			cursor = 0;
			cmd_line_len = 0;
			break;
		default:
			// A printable character, inserted at the cursor. One byte is kept
			// for the terminating NUL written on Enter: a full line drops it.
			if (c >= ' ' && c < 127 && cmd_line_len < CMD_BUF_SIZE - 1) {
				for (i = cmd_line_len; i > cursor; i--)
					con_line[i] = con_line[i - 1];
				con_line[cursor] = c;
				cmd_line_len++;
				write_char_no_syslog(con_line[cursor++]);
				if (cursor < cmd_line_len)
					redraw();
			}
		}
	}
}
