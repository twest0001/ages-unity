// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages::Array<T>: a growable array of trivially copyable T on host memory.
// No exceptions: every call that can allocate returns false and leaves the array unchanged.
#ifndef AGES_CORE_ARRAY_HPP
#define AGES_CORE_ARRAY_HPP

#include <string.h>

#include "ages/core/host.hpp"

namespace ages {

template <class T>
class Array {
    static_assert(__is_trivially_copyable(T), "ages::Array holds trivially copyable types only");

public:
    Array() = default;
    explicit Array(Host host, uint32_t tag = AGES_MEM_STATE) : host_(host), tag_(tag) {}
    ~Array() { reset(); }
    Array(const Array&) = delete;
    Array& operator=(const Array&) = delete;

    // Must be called (or the Host constructor used) before anything that allocates.
    void init(Host host, uint32_t tag = AGES_MEM_STATE)
    {
        reset();
        host_ = host;
        tag_ = tag;
    }
    // Free the storage. The array stays usable.
    void reset()
    {
        if (data_) host_.free(data_);
        data_ = nullptr;
        size_ = cap_ = 0;
    }
    void clear() { size_ = 0; }  // keeps the storage

    uint32_t size() const { return size_; }
    uint32_t capacity() const { return cap_; }
    bool empty() const { return size_ == 0; }
    T* data() { return data_; }
    const T* data() const { return data_; }
    T* begin() { return data_; }
    T* end() { return data_ + size_; }
    const T* begin() const { return data_; }
    const T* end() const { return data_ + size_; }
    T& operator[](uint32_t i) { return data_[i]; }
    const T& operator[](uint32_t i) const { return data_[i]; }
    T& back() { return data_[size_ - 1]; }

    bool reserve(uint32_t n)
    {
        if (n <= cap_) return true;
        if (n > kMaxSize || !host_.ok()) return false;
        uint32_t cap = cap_ < 8 ? 8 : cap_;
        while (cap < n) cap = cap > kMaxSize / 2 ? kMaxSize : cap * 2;
        T* bigger = host_.alloc<T>(cap, tag_);
        if (!bigger) return false;
        if (size_) memcpy(bigger, data_, size_t(size_) * sizeof(T));
        if (data_) host_.free(data_);
        data_ = bigger;
        cap_ = cap;
        return true;
    }
    // New elements are zero-filled.
    bool resize(uint32_t n)
    {
        if (!reserve(n)) return false;
        if (n > size_) memset(static_cast<void*>(data_ + size_), 0, size_t(n - size_) * sizeof(T));
        size_ = n;
        return true;
    }
    bool push(const T& value)
    {
        const T copy = value;  // `value` may point into this array
        if (size_ == cap_ && !reserve(size_ + 1)) return false;
        data_[size_++] = copy;
        return true;
    }
    // `src` must not point into this array.
    bool append(const T* src, uint32_t n)
    {
        if (n == 0) return true;
        if (n > kMaxSize - size_ || !reserve(size_ + n)) return false;
        memcpy(static_cast<void*>(data_ + size_), src, size_t(n) * sizeof(T));
        size_ += n;
        return true;
    }
    bool insert(uint32_t at, const T& value)
    {
        const T copy = value;
        if (at > size_ || (size_ == cap_ && !reserve(size_ + 1))) return false;
        memmove(static_cast<void*>(data_ + at + 1), data_ + at, size_t(size_ - at) * sizeof(T));
        data_[at] = copy;
        ++size_;
        return true;
    }
    void pop() { if (size_) --size_; }
    void remove_at(uint32_t i)  // keeps order
    {
        if (i >= size_) return;
        memmove(static_cast<void*>(data_ + i), data_ + i + 1, size_t(size_ - i - 1) * sizeof(T));
        --size_;
    }
    void remove_swap(uint32_t i)  // moves the last element into the hole
    {
        if (i >= size_) return;
        data_[i] = data_[--size_];
    }
    void swap(Array& other)
    {
        swap_value(host_, other.host_);
        swap_value(tag_, other.tag_);
        swap_value(data_, other.data_);
        swap_value(size_, other.size_);
        swap_value(cap_, other.cap_);
    }

private:
    static constexpr uint32_t kMaxSize = 0x7FFFFFFFu;
    template <class U>
    static void swap_value(U& a, U& b)
    {
        U t = a;
        a = b;
        b = t;
    }
    Host host_;
    uint32_t tag_ = AGES_MEM_STATE;
    T* data_ = nullptr;
    uint32_t size_ = 0;
    uint32_t cap_ = 0;
};

}  // namespace ages

#endif
