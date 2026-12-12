// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Minimal JSON writer for debug_actor_json.
#ifndef AGES_AB_JSON_HPP
#define AGES_AB_JSON_HPP

#include <stdio.h>

#include "ages/core/array.hpp"

namespace ages {
namespace ab {

class JsonWriter {
public:
    explicit JsonWriter(Host host) : out_(host, AGES_MEM_TEMP) {}

    void begin_object(const char* key = nullptr) { open(key, '{'); }
    void end_object() { close('}'); }
    void begin_array(const char* key = nullptr) { open(key, '['); }
    void end_array() { close(']'); }
    void number(const char* key, double v)
    {
        char buf[40];
        if (v != v || v > 1e300 || v < -1e300) v = 0;
        prefix(key);
        const int n = snprintf(buf, sizeof buf, "%.9g", v);
        put(buf, uint32_t(n));
    }
    void integer(const char* key, uint64_t v)
    {
        char buf[24];
        prefix(key);
        const int n = snprintf(buf, sizeof buf, "%llu", static_cast<unsigned long long>(v));
        put(buf, uint32_t(n));
    }
    void boolean(const char* key, bool v)
    {
        prefix(key);
        put(v ? "true" : "false", v ? 4u : 5u);
    }
    const char* data() const { return out_.data(); }
    uint32_t size() const { return out_.size(); }
    bool ok() const { return ok_; }

private:
    void put(const char* s, uint32_t n) { ok_ = ok_ && out_.append(s, n); }
    void ch(char c) { ok_ = ok_ && out_.push(c); }
    void prefix(const char* key)  // keys are library literals: no escaping needed
    {
        if (comma_) ch(',');
        comma_ = true;
        if (!key) return;
        ch('"');
        put(key, uint32_t(strlen(key)));
        put("\":", 2);
    }
    void open(const char* key, char c)
    {
        prefix(key);
        ch(c);
        comma_ = false;
    }
    void close(char c)
    {
        ch(c);
        comma_ = true;
    }
    Array<char> out_;
    bool comma_ = false;
    bool ok_ = true;
};

}  // namespace ab
}  // namespace ages

#endif
