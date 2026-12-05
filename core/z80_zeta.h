/* The few Zeta definitions redcode/Z80 needs (Z80_EXTERNAL_HEADER), so the core builds freestanding:
 * on the Mac and with JieLi's clang for the FM-1 alike. Little-endian targets only (both are). */
#ifndef Z80_ZETA_H
#define Z80_ZETA_H

#include <stdint.h>

typedef uint8_t  zuint8;
typedef uint16_t zuint16;
typedef uint32_t zuint32;
typedef int8_t   zsint8;
typedef int16_t  zsint16;
typedef int32_t  zsint32;
typedef __SIZE_TYPE__ zusize;
typedef int zsint;
typedef unsigned int zuint;
typedef uint8_t  zbool;
typedef char     zchar;

typedef union {
    zuint16 uint16_value;
    zuint16 uint16_array[1];
    zuint8  uint8_array[2];
    struct { zuint8 at_0, at_1; } uint8_values;
} ZInt16;

typedef union {
    zuint32 uint32_value;
    zuint32 uint32_array[1];
    zuint16 uint16_array[2];
    zuint8  uint8_array[4];
    struct { zuint16 at_0, at_1; } uint16_values;
    struct { zuint8 at_0, at_1, at_2, at_3; } uint8_values;
} ZInt32;

#define Z_NULL  ((void *)0)
#define Z_TRUE  1
#define Z_FALSE 0
#define Z_EMPTY
#define Z_CAST(type) (type)
#define Z_UNUSED(x) (void)(x);
#define Z_ALWAYS_INLINE __inline__ __attribute__((always_inline))
#define Z_MEMBER_OFFSET(type, member) __builtin_offsetof(type, member)
#define Z_UINT16(v) ((zuint16)(v))
#define Z_UINT32(v) ((zuint32)(v##U))
#define Z_USIZE(v)  ((zusize)(v))
#define Z_USIZE_MAXIMUM ((zusize)~(zusize)0)
/* The value whose bytes in memory read as v's in big-endian order: a byte swap on these targets. */
#define Z_UINT16_BIG_ENDIAN(v) ((zuint16)((((zuint16)(v)) << 8) | (((zuint16)(v)) >> 8)))
#define Z_UINT32_BIG_ENDIAN(v) ((zuint32)(((((zuint32)(v)) & 0xFFu) << 24) | ((((zuint32)(v)) & 0xFF00u) << 8) | \
                                           ((((zuint32)(v)) >> 8) & 0xFF00u) | (((zuint32)(v)) >> 24)))
#define Z_UINT8_ROTATE_LEFT(v, n)  ((zuint8)(((zuint8)(v) << (n)) | ((zuint8)(v) >> (8 - (n)))))
#define Z_UINT8_ROTATE_RIGHT(v, n) ((zuint8)(((zuint8)(v) >> (n)) | ((zuint8)(v) << (8 - (n)))))
#define Z_API_IMPORT
#define Z_API_EXPORT
#define Z_MICROSOFT_STD_CALL
#ifdef __cplusplus
#define Z_EXTERN_C_BEGIN extern "C" {
#define Z_EXTERN_C_END   }
#else
#define Z_EXTERN_C_BEGIN
#define Z_EXTERN_C_END
#endif

#endif
