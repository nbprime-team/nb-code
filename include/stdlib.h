/* stdlib.h -- the TCC runtime's allocation and number conversion (rt_core.o). */
#ifndef _STDLIB_H
#define _STDLIB_H

void *malloc(unsigned n);
void *calloc(unsigned n, unsigned size);
void  free(void *p);

int   atoi(const char *s);
long  atol(const char *s);
double atof(const char *s);
long  strtol(const char *s, char **end, int base);
double strtod(const char *s, char **end);
void  qsort(void *base, unsigned n, unsigned size,
	    int (*cmp)(const void *, const void *));
void *bsearch(const void *key, const void *base, unsigned n, unsigned size,
	      int (*cmp)(const void *, const void *));
int   abs(int v);
long  labs(long v);
char *itoa(int v, char *buf, int base);
char *ltoa(long v, char *buf, int base);

#endif
