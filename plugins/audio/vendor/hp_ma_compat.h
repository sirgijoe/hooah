/* hp_ma_compat.h: written for this plugin (not upstream code, no license of its own beyond the plugin's).
   miniaudio bundles dr_wav, dr_flac and dr_mp3 renamed with an ma_ prefix and leaning on a few of miniaudio's own
   typedefs; this header supplies exactly those, and makes every function `static` so the plugin exports only hp_audio_*.
   Values of the error codes are miniaudio's. Include it before ma_dr_wav.h, ma_dr_flac.h, ma_dr_mp3.h. */
#ifndef HP_MA_COMPAT_H
#define HP_MA_COMPAT_H
#include <stddef.h>
#include <stdint.h>
#include <limits.h>
typedef int8_t   ma_int8;
typedef uint8_t  ma_uint8;
typedef int16_t  ma_int16;
typedef uint16_t ma_uint16;
typedef int32_t  ma_int32;
typedef uint32_t ma_uint32;
typedef int64_t  ma_int64;
typedef uint64_t ma_uint64;
typedef uintptr_t ma_uintptr;
typedef ma_uint8  ma_bool8;
typedef ma_uint32 ma_bool32;
#define MA_TRUE  1
#define MA_FALSE 0
typedef int ma_result;
#define MA_SUCCESS         0
#define MA_ERROR          (-1)
#define MA_INVALID_ARGS   (-2)
#define MA_OUT_OF_MEMORY  (-4)
#define MA_INVALID_FILE   (-10)
#define MA_AT_END         (-17)
#define MA_BAD_SEEK       (-25)
#define MA_INVALID_DATA   (-33)
#define MA_CRC_MISMATCH   (-100)
#define MA_SIZE_MAX    SIZE_MAX
#define MA_UINT64_MAX  UINT64_MAX
#define MA_API     static
#define MA_PRIVATE static
#if defined(__GNUC__)
#define MA_INLINE inline __attribute__((always_inline))
#elif defined(_MSC_VER)
#define MA_INLINE __forceinline
#else
#define MA_INLINE
#endif
#if UINTPTR_MAX > 0xFFFFFFFFu
#define MA_64BIT
#endif
#if defined(__x86_64__) || (defined(_M_X64) && !defined(_M_ARM64EC))
#define MA_X64
#elif defined(__i386) || defined(_M_IX86)
#define MA_X86
#elif defined(__arm__) || defined(__aarch64__) || defined(_M_ARM) || defined(_M_ARM64)
#define MA_ARM
#endif
typedef struct {
    void* pUserData;
    void* (* onMalloc)(size_t sz, void* pUserData);
    void* (* onRealloc)(void* p, size_t sz, void* pUserData);
    void  (* onFree)(void* p, void* pUserData);
} ma_allocation_callbacks;
#endif
