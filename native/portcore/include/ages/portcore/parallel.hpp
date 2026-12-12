// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Locks, ParallelFor / ParallelTransformReduce, and serial stand-ins for tasks.
// Fan-out (design 6.2): serial unless at least one call that opted in is in
// flight; chunk boundaries depend only on the item count and the call site, never
// on the worker count.
#ifndef AGES_PORTCORE_PARALLEL_HPP
#define AGES_PORTCORE_PARALLEL_HPP

#include <atomic>

#include "ages/portcore/array.hpp"
#include "ages/portcore/function.hpp"

/* ---- locks -------------------------------------------------------------------- */
class FCriticalSection {
public:
    FCriticalSection() = default;
    FCriticalSection(const FCriticalSection&) {}  // a copy gets its own unlocked state
    FCriticalSection& operator=(const FCriticalSection&) { return *this; }
    void Lock()
    {
        while (Flag.test_and_set(std::memory_order_acquire)) {
        }
    }
    void Unlock() { Flag.clear(std::memory_order_release); }
    bool TryLock() { return !Flag.test_and_set(std::memory_order_acquire); }

private:
    std::atomic_flag Flag = ATOMIC_FLAG_INIT;
};
class FScopeLock {
public:
    explicit FScopeLock(FCriticalSection* cs) : Cs(cs) { Cs->Lock(); }
    ~FScopeLock() { Unlock(); }
    void Unlock()
    {
        if (Cs) Cs->Unlock();
        Cs = nullptr;
    }
    FScopeLock(const FScopeLock&) = delete;
    FScopeLock& operator=(const FScopeLock&) = delete;

private:
    FCriticalSection* Cs;
};
template <class M>
class TScopeLock {
public:
    explicit TScopeLock(M& m) : Mutex_(&m) { Mutex_->Lock(); }
    ~TScopeLock() { Unlock(); }
    void Unlock()
    {
        if (Mutex_) Mutex_->Unlock();
        Mutex_ = nullptr;
    }
    TScopeLock(const TScopeLock&) = delete;
    TScopeLock& operator=(const TScopeLock&) = delete;

private:
    M* Mutex_;
};
// Single writer by contract: no locking at all.
struct FTransactionallySafeMutex {
    void Lock() {}
    void Unlock() {}
};
struct FTransactionallySafeCriticalSection : FTransactionallySafeMutex {};

namespace UE {
using FMutex = ::FCriticalSection;
template <class M>
using TScopeLock = ::TScopeLock<M>;
template <class M>
using TUniqueLock = ::TScopeLock<M>;
using FTransactionallySafeMutex = ::FTransactionallySafeMutex;
}  // namespace UE

/* ---- parallel for ------------------------------------------------------------- */
enum class EParallelForFlags {
    None = 0,
    ForceSingleThread = 1,
    Unbalanced = 2,
    PumpRenderingThread = 4,
    BackgroundPriority = 8,
};
ENUM_CLASS_FLAGS(EParallelForFlags)

namespace ages {
namespace portcore {

// Raised and lowered around calls that set AGES_GEOM_EXEC_PARALLEL.
void parallel_enable();
void parallel_disable();
bool parallel_enabled();

// Default minimum chunk size for the cheap-body loops.
constexpr int32 kMinChunk = 1024;
// max(min_chunk, ceil(n / 64)): depends only on the arguments.
constexpr int32 chunk_size(int32 n, int32 min_chunk)
{
    const int32 per = n / 64 + (n % 64 ? 1 : 0);
    return per > min_chunk ? per : min_chunk;
}
// Calls body(begin, end) for each chunk, possibly concurrently.
void parallel_chunks(int32 n, int32 chunk, const TFunctionRef<void(int32, int32)>& body);

}  // namespace portcore
}  // namespace ages

template <class F>
void ParallelFor(int32 Num, F&& Body, EParallelForFlags Flags)
{
    if (Num <= 0) return;
    const int32 min_chunk = EnumHasAnyFlags(Flags, EParallelForFlags::Unbalanced) ? 1 : ages::portcore::kMinChunk;
    const int32 chunk = ages::portcore::chunk_size(Num, min_chunk);
    if (EnumHasAnyFlags(Flags, EParallelForFlags::ForceSingleThread) || chunk >= Num ||
        !ages::portcore::parallel_enabled()) {
        for (int32 i = 0; i < Num; ++i) Body(i);
        return;
    }
    ages::portcore::parallel_chunks(Num, chunk, [&Body](int32 begin, int32 end) {
        for (int32 i = begin; i < end; ++i) Body(i);
    });
}
template <class F>
void ParallelFor(int32 Num, F&& Body, bool bForceSingleThread = false, bool bPumpRenderingThread = false)
{
    (void)bPumpRenderingThread;
    ParallelFor(Num, Forward<F>(Body), bForceSingleThread ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None);
}
// Named form with a minimum batch size.
template <class F>
void ParallelFor(const TCHAR*, int32 Num, int32 MinBatchSize, F&& Body, EParallelForFlags Flags = EParallelForFlags::None)
{
    if (Num <= 0) return;
    const int32 chunk = ages::portcore::chunk_size(Num, MinBatchSize < 1 ? 1 : MinBatchSize);
    if (EnumHasAnyFlags(Flags, EParallelForFlags::ForceSingleThread) || chunk >= Num ||
        !ages::portcore::parallel_enabled()) {
        for (int32 i = 0; i < Num; ++i) Body(i);
        return;
    }
    ages::portcore::parallel_chunks(Num, chunk, [&Body](int32 begin, int32 end) {
        for (int32 i = begin; i < end; ++i) Body(i);
    });
}

/* ---- tasks: run at once on the calling thread ---------------------------------- */
#define UE_SOURCE_LOCATION ""
namespace UE {
namespace Tasks {
struct FTask {
    void Wait() const {}
    bool IsCompleted() const { return true; }
};
template <class Body, class... Extra>
FTask Launch(const TCHAR*, Body&& body, Extra&&...)
{
    body();
    return FTask();
}
template <class Tasks>
void Wait(const Tasks&) {}
}  // namespace Tasks
}  // namespace UE

enum class EAsyncExecution { TaskGraph, TaskGraphMainThread, Thread, ThreadPool, LargeThreadPool, ThreadIfForkSafe };
template <class T>
class TFuture {
public:
    TFuture() = default;
    explicit TFuture(T v) : Value(MoveTemp(v)) {}
    bool IsValid() const { return Value.IsSet(); }
    bool IsReady() const { return Value.IsSet(); }
    void Wait() const {}
    T Get() const { return Value.GetValue(); }
    T Consume() { return MoveTemp(Value.GetValue()); }

private:
    TOptional<T> Value;
};
template <>
class TFuture<void> {
public:
    bool IsValid() const { return true; }
    bool IsReady() const { return true; }
    void Wait() const {}
    void Get() const {}
};
template <class F>
auto Async(EAsyncExecution, F&& f) -> TFuture<decltype(f())>
{
    if constexpr (std::is_void_v<decltype(f())>) {
        f();
        return TFuture<void>();
    } else {
        return TFuture<decltype(f())>(f());
    }
}

/* ---- atomics ------------------------------------------------------------------- */
template <class T>
class TAtomic {
public:
    TAtomic() : V(T()) {}
    TAtomic(T v) : V(v) {}
    TAtomic& operator=(T v) { V.store(v); return *this; }
    operator T() const { return V.load(); }
    T Load() const { return V.load(); }
    void Store(T v) { V.store(v); }
    T Exchange(T v) { return V.exchange(v); }
    bool CompareExchange(T& expected, T desired) { return V.compare_exchange_strong(expected, desired); }
    T operator++() { return V.fetch_add(1) + 1; }
    T operator++(int) { return V.fetch_add(1); }
    T operator--() { return V.fetch_sub(1) - 1; }
    T operator+=(T d) { return V.fetch_add(d) + d; }

private:
    std::atomic<T> V;
};

struct FPlatformAtomics {
    static int32 InterlockedIncrement(volatile int32* v) { return __atomic_add_fetch(v, 1, __ATOMIC_SEQ_CST); }
    static int32 InterlockedDecrement(volatile int32* v) { return __atomic_sub_fetch(v, 1, __ATOMIC_SEQ_CST); }
    static int32 InterlockedAdd(volatile int32* v, int32 a) { return __atomic_fetch_add(v, a, __ATOMIC_SEQ_CST); }
    static int32 InterlockedCompareExchange(volatile int32* v, int32 ex, int32 cmp)
    {
        __atomic_compare_exchange_n(v, &cmp, ex, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
        return cmp;
    }
    static int32 InterlockedExchange(volatile int32* v, int32 e) { return __atomic_exchange_n(v, e, __ATOMIC_SEQ_CST); }
    static int32 AtomicRead(volatile const int32* v) { return __atomic_load_n(v, __ATOMIC_SEQ_CST); }
};

#endif
