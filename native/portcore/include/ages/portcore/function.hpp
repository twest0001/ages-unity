// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// TFunctionRef (non-owning), TFunction and TUniqueFunction (owning, on the host
// allocator), TOptional, TUniquePtr, TPimplPtr, TSharedPtr.
#ifndef AGES_PORTCORE_FUNCTION_HPP
#define AGES_PORTCORE_FUNCTION_HPP

#include <atomic>

#include "ages/portcore/templates.hpp"

template <class Sig>
class TFunctionRef;
template <class Sig>
class TFunction;
template <class Sig>
class TUniqueFunction;

template <class R, class... A>
class TFunctionRef<R(A...)> {
public:
    template <class F, std::enable_if_t<!std::is_same_v<std::decay_t<F>, TFunctionRef> &&
                                            std::is_invocable_r_v<R, F&, A...>, int> = 0>
    TFunctionRef(F&& f)
    {
        typedef std::remove_reference_t<F> Fn;
        if constexpr (std::is_function_v<Fn>) {
            Obj = reinterpret_cast<void*>(&f);
            Call = [](void* o, A... a) -> R { return reinterpret_cast<Fn*>(o)(Forward<A>(a)...); };
        } else {
            Obj = const_cast<void*>(static_cast<const void*>(__builtin_addressof(f)));
            Call = [](void* o, A... a) -> R { return (*static_cast<Fn*>(o))(Forward<A>(a)...); };
        }
    }
    TFunctionRef(const TFunctionRef&) = default;
    R operator()(A... a) const { return Call(Obj, Forward<A>(a)...); }

private:
    void* Obj;
    R (*Call)(void*, A...);
};

namespace ages {
namespace portcore {

template <class R, class... A>
class FunctionStorage {
public:
    struct Ops {
        R (*Call)(void*, A...);
        void* (*Clone)(const void*);  // null for move-only callables
        void (*Destroy)(void*);
    };
    template <class F, bool Copyable>
    static const Ops* ops_for()
    {
        static const Ops ops = {
            [](void* o, A... a) -> R { return (*static_cast<F*>(o))(Forward<A>(a)...); },
            clone_fn<F, Copyable>(),
            [](void* o) {
                static_cast<F*>(o)->~F();
                mem_free(o);
            }};
        return &ops;
    }
    template <class F, bool Copyable>
    static constexpr auto clone_fn() -> void* (*)(const void*)
    {
        if constexpr (Copyable) {
            return [](const void* o) -> void* {
                void* p = mem_alloc(sizeof(F), alignof(F));
                return ::new (p) F(*static_cast<const F*>(o));
            };
        } else {
            return nullptr;
        }
    }
    template <class F, bool Copyable>
    void set(F&& f)
    {
        typedef std::decay_t<F> D;
        void* p = mem_alloc(sizeof(D), alignof(D));
        Obj = ::new (p) D(Forward<F>(f));
        Table = ops_for<D, Copyable>();
    }
    void copy_from(const FunctionStorage& o)
    {
        if (o.Obj && o.Table->Clone) {
            Obj = o.Table->Clone(o.Obj);
            Table = o.Table;
        }
    }
    void move_from(FunctionStorage& o)
    {
        Obj = o.Obj;
        Table = o.Table;
        o.Obj = nullptr;
        o.Table = nullptr;
    }
    void reset()
    {
        if (Obj) Table->Destroy(Obj);
        Obj = nullptr;
        Table = nullptr;
    }
    void* Obj = nullptr;
    const Ops* Table = nullptr;
};

template <class F>
inline bool is_null_callable(const F& f)
{
    if constexpr (std::is_pointer_v<F> || std::is_member_pointer_v<F>) return f == nullptr;
    else {
        (void)f;
        return false;
    }
}

}  // namespace portcore
}  // namespace ages

template <class R, class... A>
class TFunction<R(A...)> {
    typedef ages::portcore::FunctionStorage<R, A...> Storage;

public:
    TFunction() = default;
    TFunction(decltype(nullptr)) {}
    template <class F, std::enable_if_t<!std::is_same_v<std::decay_t<F>, TFunction> &&
                                            std::is_invocable_r_v<R, std::decay_t<F>&, A...>, int> = 0>
    TFunction(F&& f)
    {
        if (!ages::portcore::is_null_callable(f)) S.template set<F, true>(Forward<F>(f));
    }
    TFunction(const TFunction& o) { S.copy_from(o.S); }
    TFunction(TFunction&& o) noexcept { S.move_from(o.S); }
    ~TFunction() { S.reset(); }
    TFunction& operator=(const TFunction& o)
    {
        if (this != &o) {
            TFunction t(o);
            S.reset();
            S.move_from(t.S);
        }
        return *this;
    }
    TFunction& operator=(TFunction&& o) noexcept
    {
        if (this != &o) {
            S.reset();
            S.move_from(o.S);
        }
        return *this;
    }
    TFunction& operator=(decltype(nullptr))
    {
        S.reset();
        return *this;
    }
    explicit operator bool() const { return S.Obj != nullptr; }
    bool IsSet() const { return S.Obj != nullptr; }
    bool operator==(decltype(nullptr)) const { return S.Obj == nullptr; }
    bool operator!=(decltype(nullptr)) const { return S.Obj != nullptr; }
    void Reset() { S.reset(); }
    R operator()(A... a) const
    {
        check(S.Obj);
        return S.Table->Call(S.Obj, Forward<A>(a)...);
    }

private:
    Storage S;
};

template <class R, class... A>
class TUniqueFunction<R(A...)> {
    typedef ages::portcore::FunctionStorage<R, A...> Storage;

public:
    TUniqueFunction() = default;
    TUniqueFunction(decltype(nullptr)) {}
    template <class F, std::enable_if_t<!std::is_same_v<std::decay_t<F>, TUniqueFunction> &&
                                            std::is_invocable_r_v<R, std::decay_t<F>&, A...>, int> = 0>
    TUniqueFunction(F&& f)
    {
        if (!ages::portcore::is_null_callable(f)) S.template set<F, false>(Forward<F>(f));
    }
    TUniqueFunction(TUniqueFunction&& o) noexcept { S.move_from(o.S); }
    TUniqueFunction& operator=(TUniqueFunction&& o) noexcept
    {
        if (this != &o) {
            S.reset();
            S.move_from(o.S);
        }
        return *this;
    }
    ~TUniqueFunction() { S.reset(); }
    explicit operator bool() const { return S.Obj != nullptr; }
    void Reset() { S.reset(); }
    R operator()(A... a) const
    {
        check(S.Obj);
        return S.Table->Call(S.Obj, Forward<A>(a)...);
    }

private:
    Storage S;
};

/* ---- TOptional ---------------------------------------------------------------- */
struct FNullOpt {};
static constexpr FNullOpt NullOpt{};

template <class T>
class TOptional {
public:
    TOptional() {}
    TOptional(FNullOpt) {}
    TOptional(const T& v) { Emplace(v); }
    TOptional(T&& v) { Emplace(MoveTemp(v)); }
    TOptional(const TOptional& o) { if (o.bSet) Emplace(o.Value_); }
    TOptional(TOptional&& o) noexcept { if (o.bSet) Emplace(MoveTemp(o.Value_)); }
    ~TOptional() { Reset(); }
    TOptional& operator=(const TOptional& o)
    {
        if (this != &o) {
            if (o.bSet) { T tmp(o.Value_); Emplace(MoveTemp(tmp)); }
            else Reset();
        }
        return *this;
    }
    TOptional& operator=(TOptional&& o) noexcept
    {
        if (this != &o) {
            if (o.bSet) Emplace(MoveTemp(o.Value_));
            else Reset();
        }
        return *this;
    }
    TOptional& operator=(const T& v) { T tmp(v); Emplace(MoveTemp(tmp)); return *this; }
    TOptional& operator=(T&& v) { Emplace(MoveTemp(v)); return *this; }
    template <class... A>
    T& Emplace(A&&... a)
    {
        Reset();
        ::new (static_cast<void*>(&Value_)) T(Forward<A>(a)...);
        bSet = true;
        return Value_;
    }
    void Reset()
    {
        if (bSet) {
            Value_.~T();
            bSet = false;
        }
    }
    bool IsSet() const { return bSet; }
    explicit operator bool() const { return bSet; }
    T& GetValue() { check(bSet); return Value_; }
    const T& GetValue() const { check(bSet); return Value_; }
    const T& Get(const T& fallback) const { return bSet ? Value_ : fallback; }
    T* GetPtrOrNull() { return bSet ? &Value_ : nullptr; }
    const T* GetPtrOrNull() const { return bSet ? &Value_ : nullptr; }
    T* operator->() { check(bSet); return &Value_; }
    const T* operator->() const { check(bSet); return &Value_; }
    T& operator*() { check(bSet); return Value_; }
    const T& operator*() const { check(bSet); return Value_; }
    bool operator==(const TOptional& o) const
    {
        return bSet == o.bSet && (!bSet || Value_ == o.Value_);
    }
    bool operator!=(const TOptional& o) const { return !(*this == o); }

private:
    union {
        T Value_;
        unsigned char Dummy_;
    };
    bool bSet = false;
};

/* ---- TUniquePtr --------------------------------------------------------------- */
template <class T>
struct TDefaultDelete {
    void operator()(T* p) const { delete p; }
};
template <class T>
struct TDefaultDelete<T[]> {
    void operator()(T* p) const { delete[] p; }
};

template <class T, class D = TDefaultDelete<T>>
class TUniquePtr {
    template <class, class>
    friend class TUniquePtr;
    typedef std::remove_extent_t<T> E;

public:
    TUniquePtr() : Ptr(nullptr) {}
    TUniquePtr(decltype(nullptr)) : Ptr(nullptr) {}
    explicit TUniquePtr(E* p) : Ptr(p) {}
    TUniquePtr(TUniquePtr&& o) noexcept : Ptr(o.Release()) {}
    template <class U, class DU, std::enable_if_t<std::is_convertible_v<U*, E*> && !std::is_array_v<U>, int> = 0>
    TUniquePtr(TUniquePtr<U, DU>&& o) noexcept : Ptr(o.Release())
    {
    }
    ~TUniquePtr() { Reset(); }
    TUniquePtr& operator=(TUniquePtr&& o) noexcept
    {
        if (this != &o) Reset(o.Release());
        return *this;
    }
    template <class U, class DU, std::enable_if_t<std::is_convertible_v<U*, E*> && !std::is_array_v<U>, int> = 0>
    TUniquePtr& operator=(TUniquePtr<U, DU>&& o) noexcept
    {
        Reset(o.Release());
        return *this;
    }
    TUniquePtr& operator=(decltype(nullptr))
    {
        Reset();
        return *this;
    }
    TUniquePtr(const TUniquePtr&) = delete;
    TUniquePtr& operator=(const TUniquePtr&) = delete;

    E* Get() const { return Ptr; }
    E* Release()
    {
        E* p = Ptr;
        Ptr = nullptr;
        return p;
    }
    void Reset(E* p = nullptr)
    {
        E* old = Ptr;
        Ptr = p;
        if (old) D()(old);
    }
    bool IsValid() const { return Ptr != nullptr; }
    explicit operator bool() const { return Ptr != nullptr; }
    E* operator->() const { check(Ptr); return Ptr; }
    E& operator*() const { check(Ptr); return *Ptr; }
    E& operator[](size_t i) const { return Ptr[i]; }
    bool operator==(decltype(nullptr)) const { return Ptr == nullptr; }
    bool operator!=(decltype(nullptr)) const { return Ptr != nullptr; }
    bool operator==(const TUniquePtr& o) const { return Ptr == o.Ptr; }
    bool operator!=(const TUniquePtr& o) const { return Ptr != o.Ptr; }

private:
    E* Ptr;
};
template <class T, class... A, std::enable_if_t<!std::is_array_v<T>, int> = 0>
TUniquePtr<T> MakeUnique(A&&... a)
{
    return TUniquePtr<T>(new T(Forward<A>(a)...));
}
template <class T, std::enable_if_t<std::is_array_v<T>, int> = 0>
TUniquePtr<T> MakeUnique(size_t n)
{
    return TUniquePtr<T>(new std::remove_extent_t<T>[n]());
}
// As in Unreal, the deleter is captured where MakePimpl sees the complete type,
// so the owner's header may only forward-declare T (a TUniquePtr would delete an
// incomplete type there and skip its destructor).
template <class T>
class TPimplPtr {
public:
    TPimplPtr() = default;
    TPimplPtr(decltype(nullptr)) {}
    TPimplPtr(T* p, void (*deleter)(T*)) : Ptr(p), Deleter(deleter) {}
    TPimplPtr(TPimplPtr&& o) noexcept : Ptr(o.Ptr), Deleter(o.Deleter) { o.Ptr = nullptr; }
    ~TPimplPtr() { Reset(); }
    TPimplPtr& operator=(TPimplPtr&& o) noexcept
    {
        if (this != &o) {
            Reset();
            Ptr = o.Ptr;
            Deleter = o.Deleter;
            o.Ptr = nullptr;
        }
        return *this;
    }
    TPimplPtr& operator=(decltype(nullptr))
    {
        Reset();
        return *this;
    }
    TPimplPtr(const TPimplPtr&) = delete;
    TPimplPtr& operator=(const TPimplPtr&) = delete;

    void Reset()
    {
        T* old = Ptr;
        Ptr = nullptr;
        if (old) Deleter(old);
    }
    T* Get() const { return Ptr; }
    bool IsValid() const { return Ptr != nullptr; }
    explicit operator bool() const { return Ptr != nullptr; }
    T* operator->() const { check(Ptr); return Ptr; }
    T& operator*() const { check(Ptr); return *Ptr; }

private:
    T* Ptr = nullptr;
    void (*Deleter)(T*) = nullptr;
};
template <class T, class... A>
TPimplPtr<T> MakePimpl(A&&... a)
{
    return TPimplPtr<T>(new T(Forward<A>(a)...), [](T* p) { delete p; });
}

/* ---- TSharedPtr ---------------------------------------------------------------- */
template <class T>
class TSharedPtr {
    template <class>
    friend class TSharedPtr;
    struct Ctrl {
        std::atomic<int32> Count;
        void* Object;
        void (*Destroy)(void*);
    };

public:
    TSharedPtr() = default;
    TSharedPtr(decltype(nullptr)) {}
    explicit TSharedPtr(T* p) : Ptr(p)
    {
        if (p) {
            C = static_cast<Ctrl*>(ages::portcore::mem_alloc(sizeof(Ctrl), alignof(Ctrl)));
            ::new (&C->Count) std::atomic<int32>(1);
            C->Object = p;
            C->Destroy = [](void* o) { delete static_cast<T*>(o); };
        }
    }
    TSharedPtr(const TSharedPtr& o) : Ptr(o.Ptr), C(o.C) { Acquire(); }
    TSharedPtr(TSharedPtr&& o) noexcept : Ptr(o.Ptr), C(o.C) { o.Ptr = nullptr; o.C = nullptr; }
    template <class U, std::enable_if_t<std::is_convertible_v<U*, T*>, int> = 0>
    TSharedPtr(const TSharedPtr<U>& o) : Ptr(o.Ptr), C(reinterpret_cast<Ctrl*>(o.C)) { Acquire(); }
    ~TSharedPtr() { Reset(); }
    TSharedPtr& operator=(const TSharedPtr& o)
    {
        if (this != &o) {
            Reset();
            Ptr = o.Ptr;
            C = o.C;
            Acquire();
        }
        return *this;
    }
    TSharedPtr& operator=(TSharedPtr&& o) noexcept
    {
        if (this != &o) {
            Reset();
            Ptr = o.Ptr;
            C = o.C;
            o.Ptr = nullptr;
            o.C = nullptr;
        }
        return *this;
    }
    void Reset()
    {
        if (C && C->Count.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            C->Destroy(C->Object);
            ages::portcore::mem_free(C);
        }
        Ptr = nullptr;
        C = nullptr;
    }
    T* Get() const { return Ptr; }
    bool IsValid() const { return Ptr != nullptr; }
    explicit operator bool() const { return Ptr != nullptr; }
    T* operator->() const { return Ptr; }
    T& operator*() const { return *Ptr; }
    bool operator==(const TSharedPtr& o) const { return Ptr == o.Ptr; }
    bool operator!=(const TSharedPtr& o) const { return Ptr != o.Ptr; }

private:
    void Acquire()
    {
        if (C) C->Count.fetch_add(1, std::memory_order_relaxed);
    }
    T* Ptr = nullptr;
    Ctrl* C = nullptr;
};
template <class T>
using TSharedRef = TSharedPtr<T>;
template <class T, class... A>
TSharedPtr<T> MakeShared(A&&... a)
{
    return TSharedPtr<T>(new T(Forward<A>(a)...));
}

#endif
