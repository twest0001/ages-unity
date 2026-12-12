// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Host pointer, memory, logging, assertions, names, strings, fan-out and time.
#include <stdio.h>

#include "ages/portcore/portcore.hpp"

namespace ages {
namespace portcore {
namespace {

struct NameTable {
    FCriticalSection Lock;
    TArray<FString> Names;      // as first spelled
    TMap<FString, int32> Index;  // lower-case key
};

const ages_host_api* g_host = nullptr;
NameTable* g_names = nullptr;
std::atomic<int32> g_parallel{0};

void vlog(int32_t level, const char* category, const char* fmt, va_list args) AGES_PORTCORE_PRINTF(3, 0);
void vlog(int32_t level, const char* category, const char* fmt, va_list args)
{
    if (!g_host) return;
    char msg[512];
    int n = snprintf(msg, sizeof(msg), "%s: ", category);
    if (n < 0 || n >= (int)sizeof(msg)) n = 0;
    vsnprintf(msg + n, sizeof(msg) - (size_t)n, fmt, args);
    g_host->log(g_host->user, level, "geom", msg);
}

}  // namespace

void set_host(const ages_host_api* h)
{
    if (!h && g_names) {
        g_names->~NameTable();
        mem_free(g_names);
        g_names = nullptr;
    }
    g_host = h;
    if (h && !g_names) {
        void* p = mem_alloc(sizeof(NameTable), alignof(NameTable));
        g_names = ::new (p) NameTable();
        g_names->Names.Add(FString("None"));
        g_names->Index.Add(FString("none"), 0);
    }
}
const ages_host_api* host() { return g_host; }

void* mem_try_alloc(size_t size, size_t align)
{
    if (!g_host) return nullptr;
    if (align < 16) align = 16;
    return g_host->mem_alloc(g_host->user, size ? size : 1, align, AGES_MEM_GENERAL);
}
void* mem_alloc(size_t size, size_t align)
{
    void* p = mem_try_alloc(size, align);
    if (UNLIKELY(!p)) {
        // The ported containers cannot report failure (nor can Unreal's).
        logf(AGES_LOG_ERROR, "portcore", "out of memory (%zu bytes)", size);
        __builtin_trap();
    }
    return p;
}
void* mem_alloc_nofail_zero(size_t size, size_t align)
{
    void* p = mem_alloc(size, align);
    memset(p, 0, size);
    return p;
}
void mem_free(void* ptr)
{
    if (ptr && g_host) g_host->mem_free(g_host->user, ptr);
}

void logf(int32_t level, const char* category, const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vlog(level, category, fmt, args);
    va_end(args);
}
void check_failed(const char* expr, const char* file, int line)
{
    logf(AGES_LOG_ERROR, "check", "failed: %s (%s:%d)", expr, file, line);
#ifndef NDEBUG
    __builtin_trap();
#endif
}
void check_failed_msg(const char* expr, const char* file, int line, const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vlog(AGES_LOG_ERROR, "check", fmt, args);
    va_end(args);
    check_failed(expr, file, line);
}
bool ensure_failed(unsigned char* reported, const char* expr, const char* file, int line)
{
    if (!__atomic_exchange_n(reported, 1, __ATOMIC_RELAXED))
        logf(AGES_LOG_ERROR, "ensure", "failed: %s (%s:%d)", expr, file, line);
    return false;
}
bool ensure_failed_msg(unsigned char* reported, const char* expr, const char* file, int line, const char* fmt, ...)
{
    if (!__atomic_exchange_n(reported, 1, __ATOMIC_RELAXED)) {
        va_list args;
        va_start(args, fmt);
        vlog(AGES_LOG_ERROR, "ensure", fmt, args);
        va_end(args);
        logf(AGES_LOG_ERROR, "ensure", "failed: %s (%s:%d)", expr, file, line);
    }
    return false;
}

void parallel_enable() { g_parallel.fetch_add(1, std::memory_order_relaxed); }
void parallel_disable() { g_parallel.fetch_sub(1, std::memory_order_relaxed); }
bool parallel_enabled()
{
    return g_host && g_host->parallel_for && g_parallel.load(std::memory_order_relaxed) > 0;
}

void parallel_chunks(int32 n, int32 chunk, const TFunctionRef<void(int32, int32)>& body)
{
    struct Ctx {
        const TFunctionRef<void(int32, int32)>* Body;
        int32 N, Chunk;
    } ctx = {&body, n, chunk};
    const uint32 chunks = (uint32)(n / chunk + (n % chunk ? 1 : 0));
    ages_range_fn fn = [](void* user, uint32_t begin, uint32_t end, uint32_t) {
        const Ctx& c = *static_cast<const Ctx*>(user);
        for (uint32_t k = begin; k < end; ++k) {
            const int64 first = (int64)k * c.Chunk;
            const int64 last = first + c.Chunk < c.N ? first + c.Chunk : c.N;
            (*c.Body)((int32)first, (int32)last);
        }
    };
    if (g_host && g_host->parallel_for) g_host->parallel_for(g_host->user, chunks, 1, fn, &ctx);
    else fn(&ctx, 0, chunks, 0);
}

}  // namespace portcore
}  // namespace ages

/* ---- time ---------------------------------------------------------------------- */
FDateTime FDateTime::Now()
{
    const ages_host_api* h = ages::portcore::host();
    FDateTime t;
    t.Ticks = h ? (int64)h->time_ns(h->user) : 0;
    return t;
}
double FPlatformTime::Seconds() { return (double)FDateTime::Now().Ticks * 1e-9; }
uint64 FPlatformTime::Cycles64() { return (uint64)FDateTime::Now().Ticks; }

/* ---- strings ------------------------------------------------------------------- */
void FString::Vappend(const char* fmt, va_list args)
{
    char small[256];
    va_list copy;
    va_copy(copy, args);
    const int n = vsnprintf(small, sizeof(small), fmt, copy);
    va_end(copy);
    if (n <= 0) return;
    if (n < (int)sizeof(small)) {
        Concat(small, n);
        return;
    }
    TArray<char> big;
    big.SetNumUninitialized(n + 1);
    vsnprintf(big.GetData(), (size_t)n + 1, fmt, args);
    Concat(big.GetData(), n);
}
FString FString::Printf(const char* fmt, ...)
{
    FString s;
    va_list args;
    va_start(args, fmt);
    s.Vappend(fmt, args);
    va_end(args);
    return s;
}
void FString::Appendf(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    Vappend(fmt, args);
    va_end(args);
}

/* ---- names --------------------------------------------------------------------- */
FName::FName(const char* s)
{
    ages::portcore::NameTable* t = ages::portcore::g_names;
    if (!t || !s || !*s) return;
    FString lower;
    for (const char* p = s; *p; ++p) lower += (char)((*p >= 'A' && *p <= 'Z') ? *p - 'A' + 'a' : *p);
    FScopeLock lock(&t->Lock);
    if (const int32* found = t->Index.Find(lower)) {
        Index = *found;
        return;
    }
    Index = t->Names.Add(FString(s));
    t->Index.Add(lower, Index);
}
FName::FName(const char* s, int32 number) : FName(FString::Printf("%s_%d", s, number)) {}
FString FName::ToString() const
{
    ages::portcore::NameTable* t = ages::portcore::g_names;
    if (!t) return FString("None");
    FScopeLock lock(&t->Lock);
    return t->Names.IsValidIndex(Index) ? t->Names[Index] : FString("None");
}
bool FName::LexicalLess(const FName& o) const
{
    const FString a = ToString(), b = o.ToString();
    const char *p = *a, *q = *b;
    for (;; ++p, ++q) {
        const char c = (*p >= 'A' && *p <= 'Z') ? (char)(*p - 'A' + 'a') : *p;
        const char d = (*q >= 'A' && *q <= 'Z') ? (char)(*q - 'A' + 'a') : *q;
        if (c != d) return (uint8)c < (uint8)d;
        if (!c) return false;
    }
}
