/* stdio.h -- the TCC runtime's printf family (rt_core.o). */
#ifndef _STDIO_H
#define _STDIO_H

int printf(const char *fmt, ...);
int puts(const char *s);
int sprintf(char *buf, const char *fmt, ...);

#endif
