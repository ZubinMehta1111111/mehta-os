#ifndef MEHTA_TYPES_H
#define MEHTA_TYPES_H

#ifdef MEHTA_HOST_TEST
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#else
typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef signed short       int16_t;
typedef unsigned short     uint16_t;
typedef signed int         int32_t;
typedef unsigned int       uint32_t;
typedef signed long long   int64_t;
typedef unsigned long long uint64_t;
typedef uint32_t           size_t;
typedef int32_t            ssize_t;
typedef uint32_t           uintptr_t;

/* C2x/C23 make bool/true/false keywords; older freestanding builds need these. */
#if !defined(__STDC_VERSION__) || __STDC_VERSION__ < 202000L
typedef uint8_t bool;
#define true  1
#define false 0
#endif
#ifndef NULL
#define NULL ((void*)0)
#endif
#endif

#define MEHTA_OS_NAME    "Mehta OS"
#define MEHTA_OS_VERSION "0.2.0"
#define MEHTA_OS_ARCH    "x86-32 (i386)"

#endif
