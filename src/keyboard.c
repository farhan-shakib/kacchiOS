#include "keyboard.h"

#define KEYMAP_LEN 58

/* scancode set 1, index = scancode, 0 = ignored key */
static const char keymap[] =
    "\0\0" "1234567890-=" "\b\0" "qwertyuiop[]" "\n\0"
    "asdfghjkl;'`" "\0\\" "zxcvbnm,./" "\0*\0 ";

static const char keymap_shift[] =
    "\0\0" "!@#$%^&*()_+" "\b\0" "QWERTYUIOP{}" "\n\0"
    "ASDFGHJKL:\"~" "\0|" "ZXCVBNM<>?" "\0*\0 ";

static int shift_down = 0;

static inline unsigned char k_inb(unsigned short port)
{
    unsigned char v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

char console_getc(void)
{
    for (;;) {
        /* serial input still works (typing in the terminal) */
        if (k_inb(0x3FD) & 1) {
            return (char)k_inb(0x3F8);
        }

        /* PS/2 keyboard (typing in the QEMU window) */
        if (k_inb(0x64) & 1) {
            unsigned char sc = k_inb(0x60);

            if (sc == 0x2A || sc == 0x36) { shift_down = 1; continue; }
            if (sc == 0xAA || sc == 0xB6) { shift_down = 0; continue; }
            if (sc & 0x80) { continue; }          /* key release */

            if (sc < KEYMAP_LEN) {
                char c = shift_down ? keymap_shift[sc] : keymap[sc];
                if (c != 0) {
                    return c;
                }
            }
        }
    }
}