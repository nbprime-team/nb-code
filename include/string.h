/* string.h -- the TCC runtime's string functions (rt_core.o). */
#ifndef _STRING_H
#define _STRING_H

void *memcpy(void *dst, const void *src, unsigned n);
void *memmove(void *dst, const void *src, unsigned n);
void *memset(void *dst, int c, unsigned n);
int   memcmp(const void *a, const void *b, unsigned n);
void *memchr(const void *a, int c, unsigned n);
unsigned strlen(const char *s);
char *strcpy(char *dst, const char *src);
char *strncpy(char *dst, const char *src, unsigned n);
char *strcat(char *dst, const char *src);
char *strncat(char *dst, const char *src, unsigned n);
int   strcmp(const char *a, const char *b);
int   strncmp(const char *a, const char *b, unsigned n);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *hay, const char *needle);
char *strdup(const char *s);
char *strndup(const char *s, unsigned n);
unsigned strspn(const char *s, const char *set);
unsigned strcspn(const char *s, const char *set);
char *strpbrk(const char *s, const char *set);
int   strcasecmp(const char *a, const char *b);
int   strncasecmp(const char *a, const char *b, unsigned n);
char *strrev(char *s);
unsigned strlcpy(char *dst, const char *src, unsigned cap);
unsigned strlcat(char *dst, const char *src, unsigned cap);

#endif
