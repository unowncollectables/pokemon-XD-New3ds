/* Between the parts of the controller code and the log. */
#ifndef XD_PAD_H
#define XD_PAD_H
#include <xd_host.h>

/* Reads presses.txt if it is there; stops with the line's number if it has a mistake. */
void xd_presses_read(const char* path);
void xd_presses_add(xd_buttons* in);                        /* what it holds right now */
void xd_presses_line(const char* kind, const char* text);   /* the log has this */
#endif
