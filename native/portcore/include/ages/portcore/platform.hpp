// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Platform types, macros and assertions of the portcore shim.
#ifndef AGES_PORTCORE_PLATFORM_HPP
#define AGES_PORTCORE_PLATFORM_HPP

#include <float.h>
#include <limits.h>
#include <new>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <type_traits>

#include "ages/ages_abi.h"

typedef int8_t int8;
typedef int16_t int16;
typedef int32_t int32;
typedef int64_t int64;
typedef uint8_t uint8;
typedef uint16_t uint16;
typedef uint32_t uint32;
typedef uint64_t uint64;
typedef size_t SIZE_T;
typedef intptr_t PTRINT;
typedef uintptr_t UPTRINT;
typedef char TCHAR;
typedef char ANSICHAR;

#define TEXT(x) x
#define FORCEINLINE inline __attribute__((always_inline))
#define FORCENOINLINE __attribute__((noinline))
#define RESTRICT __restrict__
#define LIKELY(x) __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#define UE_LIKELY(x)
#define UE_UNLIKELY(x)
#define UE_NODISCARD [[nodiscard]]
#define UE_DEPRECATED(version, message)
#define UE_NONCOPYABLE(T)        \
    T(T&&) = delete;             \
    T(const T&) = delete;        \
    T& operator=(const T&) = delete; \
    T& operator=(T&&) = delete;
#define PRAGMA_DISABLE_DEPRECATION_WARNINGS
#define PRAGMA_ENABLE_DEPRECATION_WARNINGS
#define PRAGMA_DISABLE_UNREACHABLE_CODE_WARNINGS
#define PRAGMA_RESTORE_UNREACHABLE_CODE_WARNINGS
#define PRAGMA_DEFAULT_VISIBILITY_START
#define PRAGMA_DEFAULT_VISIBILITY_END
#define THIRD_PARTY_INCLUDES_START
#define THIRD_PARTY_INCLUDES_END
#define UE_AUTORTFM_ALWAYS_OPEN
#define UE_AUTORTFM_OPEN
#define UE_AUTORTFM_NOAUTORTFM
#define GEOMETRYCORE_API
#define DYNAMICMESH_API
#define GEOMETRYALGORITHMS_API
#define CORE_API
#define TRACE_CPUPROFILER_EVENT_SCOPE(name)
#define TRACE_CPUPROFILER_EVENT_SCOPE_STR(name)
#define SCOPE_CYCLE_COUNTER(name)
#define QUICK_SCOPE_CYCLE_COUNTER(name)

#ifndef NDEBUG
#define UE_BUILD_DEBUG 1
#define DO_CHECK 1
#define DO_GUARD_SLOW 1
#else
#define UE_BUILD_DEBUG 0
#define DO_CHECK 1
#define DO_GUARD_SLOW 0
#endif
#define UE_BUILD_SHIPPING 0
#define WITH_EDITOR 0
#define WITH_EDITORONLY_DATA 0
#define WITH_AUTOMATION_TESTS 0
#define WITH_MIKKTSPACE 1
#define PLATFORM_MICROSOFT 0
#define PLATFORM_ENABLE_VECTORINTRINSICS 1
#ifdef __clang__
#define PLATFORM_COMPILER_CLANG 1
#else
#define PLATFORM_COMPILER_CLANG 0
#endif
#ifdef _WIN32
#define PLATFORM_WINDOWS 1
#define PLATFORM_LINUX 0
#else
#define PLATFORM_WINDOWS 0
#define PLATFORM_LINUX 1
#endif

#define UE_PI 3.1415926535897932f
#define PI UE_PI
#define UE_DOUBLE_PI 3.141592653589793238462643383279502884197169399
#define UE_TWO_PI 6.28318530717958647692f
#define UE_HALF_PI 1.57079632679489661923f
#define UE_SQRT_2 1.4142135623730950488016887242097f
#define UE_SMALL_NUMBER 1.e-8f
#define SMALL_NUMBER UE_SMALL_NUMBER
#define UE_KINDA_SMALL_NUMBER 1.e-4f
#define KINDA_SMALL_NUMBER UE_KINDA_SMALL_NUMBER
#define UE_DOUBLE_SMALL_NUMBER 1.e-8
#define UE_DOUBLE_KINDA_SMALL_NUMBER 1.e-4
#define UE_BIG_NUMBER 3.4e+38f
#define UE_LARGE_WORLD_MAX 8796093022208.0
#define UE_LARGE_WORLD_MIN (-8796093022208.0)
#define UE_INTERNAL
#define BIG_NUMBER UE_BIG_NUMBER
#define MAX_flt FLT_MAX
#define MAX_dbl DBL_MAX
#define MAX_int8 INT8_MAX
#define MAX_int16 INT16_MAX
#define MAX_int32 INT32_MAX
#define MAX_int64 INT64_MAX
#define MIN_int32 INT32_MIN
#define MAX_uint8 UINT8_MAX
#define MAX_uint16 UINT16_MAX
#define MAX_uint32 UINT32_MAX
#define MAX_uint64 UINT64_MAX

enum { INDEX_NONE = -1 };
enum class EForceInit { ForceInit, ForceInitToZero };
static constexpr EForceInit ForceInit = EForceInit::ForceInit;
static constexpr EForceInit ForceInitToZero = EForceInit::ForceInitToZero;

#define ENUM_CLASS_FLAGS(Enum)                                                                      \
    inline constexpr Enum operator|(Enum a, Enum b)                                                 \
    { return (Enum)((__underlying_type(Enum))a | (__underlying_type(Enum))b); }                     \
    inline constexpr Enum operator&(Enum a, Enum b)                                                 \
    { return (Enum)((__underlying_type(Enum))a & (__underlying_type(Enum))b); }                     \
    inline constexpr Enum operator^(Enum a, Enum b)                                                 \
    { return (Enum)((__underlying_type(Enum))a ^ (__underlying_type(Enum))b); }                     \
    inline constexpr Enum operator~(Enum a) { return (Enum) ~(__underlying_type(Enum))a; }          \
    inline Enum& operator|=(Enum& a, Enum b) { return a = a | b; }                                  \
    inline Enum& operator&=(Enum& a, Enum b) { return a = a & b; }                                  \
    inline Enum& operator^=(Enum& a, Enum b) { return a = a ^ b; }                                  \
    inline constexpr bool operator!(Enum a) { return !(__underlying_type(Enum))a; }

template <class E>
inline constexpr bool EnumHasAnyFlags(E flags, E contains)
{
    return ((__underlying_type(E))flags & (__underlying_type(E))contains) != 0;
}
template <class E>
inline constexpr bool EnumHasAllFlags(E flags, E contains)
{
    return ((__underlying_type(E))flags & (__underlying_type(E))contains) == (__underlying_type(E))contains;
}
template <class E>
inline void EnumAddFlags(E& flags, E add)
{
    flags = (E)((__underlying_type(E))flags | (__underlying_type(E))add);
}
template <class E>
inline void EnumRemoveFlags(E& flags, E remove)
{
    flags = (E)((__underlying_type(E))flags & ~(__underlying_type(E))remove);
}

// printf format checking; plain MinGW GCC needs the gnu_printf archetype.
#if defined(__MINGW32__) && !defined(__clang__)
#define AGES_PORTCORE_PRINTF(fmt, args) __attribute__((format(gnu_printf, fmt, args)))
#else
#define AGES_PORTCORE_PRINTF(fmt, args) __attribute__((format(printf, fmt, args)))
#endif

/* ---- host, logging and assertions ----------------------------------------- */
namespace ages {
namespace portcore {

// The per-image host pointer. Set by the plugin's init(), cleared by shutdown().
// A plain pointer: no constructor runs at load time.
void set_host(const ages_host_api* host);
const ages_host_api* host();

void logf(int32_t level, const char* category, const char* fmt, ...) AGES_PORTCORE_PRINTF(3, 4);
void check_failed(const char* expr, const char* file, int line);  // logs; traps in debug builds
void check_failed_msg(const char* expr, const char* file, int line, const char* fmt, ...)
    AGES_PORTCORE_PRINTF(4, 5);
// Return false so that `ensure` yields the condition. Each site reports once.
bool ensure_failed(unsigned char* reported, const char* expr, const char* file, int line);
bool ensure_failed_msg(unsigned char* reported, const char* expr, const char* file, int line, const char* fmt, ...)
    AGES_PORTCORE_PRINTF(5, 6);

}  // namespace portcore
}  // namespace ages

#define AGES_LOG_ELogVerbosity_Fatal AGES_LOG_ERROR
#define AGES_LOG_ELogVerbosity_Error AGES_LOG_ERROR
#define AGES_LOG_ELogVerbosity_Warning AGES_LOG_WARN
#define AGES_LOG_ELogVerbosity_Display AGES_LOG_INFO
#define AGES_LOG_ELogVerbosity_Log AGES_LOG_INFO
#define AGES_LOG_ELogVerbosity_Verbose AGES_LOG_DEBUG
#define AGES_LOG_ELogVerbosity_VeryVerbose AGES_LOG_DEBUG
#define UE_LOG(Category, Verbosity, Format, ...) \
    ::ages::portcore::logf(AGES_LOG_ELogVerbosity_##Verbosity, #Category, Format, ##__VA_ARGS__)
#define UE_LOGF(Category, Verbosity, Format, ...) UE_LOG(Category, Verbosity, Format, ##__VA_ARGS__)
#define UE_CLOG(Condition, Category, Verbosity, Format, ...) \
    do { if (Condition) { UE_LOG(Category, Verbosity, Format, ##__VA_ARGS__); } } while (0)
#define DECLARE_LOG_CATEGORY_EXTERN(...)
#define DEFINE_LOG_CATEGORY(...)
#define DEFINE_LOG_CATEGORY_STATIC(...)

// Like Unreal's, the check macros are complete statements (ported code sometimes
// omits the semicolon).
#define check(expr) \
    { if (UNLIKELY(!(expr))) ::ages::portcore::check_failed(#expr, __FILE__, __LINE__); }
#define checkf(expr, format, ...) \
    { if (UNLIKELY(!(expr))) ::ages::portcore::check_failed_msg(#expr, __FILE__, __LINE__, format, ##__VA_ARGS__); }
#define verify(expr) check(expr)
#define checkNoEntry() { ::ages::portcore::check_failed("checkNoEntry", __FILE__, __LINE__); }
#define checkNoReentry()
#define checkNoRecursion()
#define unimplemented() { ::ages::portcore::check_failed("unimplemented", __FILE__, __LINE__); }
#if DO_GUARD_SLOW
#define checkSlow(expr) check(expr)
#define checkfSlow(expr, format, ...) checkf(expr, format, ##__VA_ARGS__)
#define verifySlow(expr) check(expr)
#else
// Never evaluated, but names the variables and may hold a lambda (sizeof may not).
#define checkSlow(expr) { (void)(false && !(expr)); }
#define checkfSlow(expr, format, ...) { (void)(false && !(expr)); }
#define verifySlow(expr) { (void)(expr); }
#endif
#define ensure(expr)                                                                          \
    (LIKELY(!!(expr)) || ([]() -> bool {                                                      \
         static unsigned char Reported = 0;                                                   \
         return ::ages::portcore::ensure_failed(&Reported, #expr, __FILE__, __LINE__);        \
     })())
#define ensureAlways(expr) ensure(expr)
#define ensureMsgf(expr, format, ...)                                                         \
    (LIKELY(!!(expr)) || ([&]() -> bool {                                                     \
         static unsigned char Reported = 0;                                                   \
         return ::ages::portcore::ensure_failed_msg(&Reported, #expr, __FILE__, __LINE__,     \
                                                    format, ##__VA_ARGS__);                   \
     })())
#define ensureAlwaysMsgf(expr, format, ...) ensureMsgf(expr, format, ##__VA_ARGS__)

#endif
