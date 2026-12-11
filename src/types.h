/* SPDX-License-Identifier: MIT */
#ifndef LWEIOS_TYPES_H
#define LWEIOS_TYPES_H

typedef unsigned char      u8;
typedef signed char        i8;
typedef unsigned short     u16;
typedef signed short       i16;
typedef unsigned int       u32;
typedef signed int         i32;
typedef unsigned long long u64;
typedef signed long long   i64;

#include <stddef.h>

#define ARRAY_LEN(a) (sizeof(a)/sizeof((a)[0]))

#endif
