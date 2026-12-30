#ifndef ASCLIB_DEFS_TYPES_H_
#define ASCLIB_DEFS_TYPES_H_

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifndef ASCLIB_PRIMITIVES_DEFINED_
#define ASCLIB_PRIMITIVES_DEFINED_

#ifndef _WIN32
typedef signed char        i8;
typedef short              i16;
typedef int                i32;
typedef long               i64;
typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long      u64;
#else
typedef signed char        i8;
typedef short              i16;
typedef int                i32;
typedef long long          i64;
typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long long u64;
#endif

typedef size_t  usize;
typedef ssize_t isize;

#endif // ASCLIB_PRIMITIVES_DEFINED_

#endif // ASCLIB_DEFS_TYPES_H_
