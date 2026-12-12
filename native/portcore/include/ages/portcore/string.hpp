// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// FString (narrow, UTF-8), FName (interned, case-insensitive like Unreal's),
// FText (empty stub: only progress messages use it).
#ifndef AGES_PORTCORE_STRING_HPP
#define AGES_PORTCORE_STRING_HPP

#include <stdarg.h>

#include "ages/portcore/array.hpp"
#include "ages/portcore/hash.hpp"

class FString {
public:
    FString() = default;
    FString(const char* s) { Assign(s, s ? (int32)strlen(s) : 0); }
    FString(const char* s, int32 len) { Assign(s, len); }
    const char* operator*() const { return Chars.IsEmpty() ? "" : Chars.GetData(); }
    int32 Len() const { return Chars.IsEmpty() ? 0 : Chars.Num() - 1; }
    bool IsEmpty() const { return Len() == 0; }
    void Empty() { Chars.Empty(); }
    void Reset() { Chars.Reset(); }
    FString& operator+=(const char* s) { Concat(s, s ? (int32)strlen(s) : 0); return *this; }
    FString& operator+=(const FString& s) { Concat(*s, s.Len()); return *this; }
    FString& operator+=(char c) { Concat(&c, 1); return *this; }
    void AppendChar(char c) { Concat(&c, 1); }
    void Append(const FString& s) { *this += s; }
    friend FString operator+(const FString& a, const FString& b) { FString r(a); r += b; return r; }
    friend FString operator+(const FString& a, const char* b) { FString r(a); r += b; return r; }
    friend FString operator+(const char* a, const FString& b) { FString r(a); r += b; return r; }
    bool operator==(const FString& o) const { return Equals(o); }
    bool operator!=(const FString& o) const { return !Equals(o); }
    bool operator==(const char* o) const { return strcmp(**this, o) == 0; }
    bool operator<(const FString& o) const { return strcmp(**this, *o) < 0; }
    bool Equals(const FString& o) const { return Len() == o.Len() && (Len() == 0 || memcmp(**this, *o, (size_t)Len()) == 0); }
    static FString Printf(const char* fmt, ...) AGES_PORTCORE_PRINTF(1, 2);
    void Appendf(const char* fmt, ...) AGES_PORTCORE_PRINTF(2, 3);
    static FString FromInt(int32 v) { return Printf("%d", v); }
    friend uint32 GetTypeHash(const FString& s)
    {
        uint32 h = 2166136261u;
        for (const char* p = *s; *p; ++p) h = (h ^ (uint8)*p) * 16777619u;
        return h;
    }

private:
    void Assign(const char* s, int32 len)
    {
        Chars.Reset();
        Concat(s, len);
    }
    void Concat(const char* s, int32 len)
    {
        if (len <= 0) return;
        if (!Chars.IsEmpty()) Chars.Pop();
        Chars.Append(s, len);
        Chars.Add('\0');
    }
    void Vappend(const char* fmt, va_list args) AGES_PORTCORE_PRINTF(2, 0);
    TArray<char> Chars;  // NUL-terminated when non-empty
};

enum EName { NAME_None = 0 };

// An index into the plugin's name table (see name.cpp). Index 0 is None.
class FName {
public:
    FName() = default;
    FName(EName) {}
    FName(const char* s);
    FName(const FString& s) : FName(*s) {}
    FName(const char* s, int32 number);  // "s_number", number >= 0
    FString ToString() const;
    void ToString(FString& out) const { out = ToString(); }
    bool IsNone() const { return Index == 0; }
    int32 GetComparisonIndex() const { return Index; }
    bool operator==(const FName& o) const { return Index == o.Index; }
    bool operator!=(const FName& o) const { return Index != o.Index; }
    bool operator==(const char* s) const { return *this == FName(s); }
    bool LexicalLess(const FName& o) const;
    bool operator<(const FName& o) const { return LexicalLess(o); }
    friend uint32 GetTypeHash(const FName& n) { return (uint32)n.Index; }

private:
    int32 Index = 0;
};

struct FText {
    static FText GetEmpty() { return FText(); }
    static FText FromString(const FString&) { return FText(); }
    static FText Format(const FText&, ...) { return FText(); }
    bool IsEmpty() const { return true; }
    FString ToString() const { return FString(); }
};
#define LOCTEXT(Key, Value) (FText())
#define NSLOCTEXT(Namespace, Key, Value) (FText())
#define INVTEXT(Value) (FText())

#endif
