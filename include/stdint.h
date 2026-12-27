/* stdint.h -- the fixed width types (TCC has no stdint.h of its own). */
#ifndef _STDINT_H
#define _STDINT_H

typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef short              int16_t;
typedef unsigned short     uint16_t;
typedef int                int32_t;
typedef unsigned           uint32_t;
typedef long long          int64_t;
typedef unsigned long long uint64_t;
typedef unsigned           uintptr_t;
typedef int                intptr_t;

#define INT32_MAX  2147483647
#define UINT32_MAX 4294967295u

#endif
