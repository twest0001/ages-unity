// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The few OS calls the loader needs. All paths are UTF-8.
#ifndef AGES_LOADER_PLATFORM_HPP
#define AGES_LOADER_PLATFORM_HPP

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

namespace ages {
namespace plat {

constexpr size_t kMaxPath = 1024;

struct SpinLock {  // zero-initialised = unlocked; no static constructor
    char flag;
};
void lock(SpinLock& l);
void unlock(SpinLock& l);

void* aligned_alloc_bytes(size_t size, size_t align);
void aligned_free_bytes(void* ptr);
uint64_t monotonic_ns();

FILE* open_file(const char* path, const char* mode);
// Create the file, failing (false, *exists = true) if it is already there.
bool create_new_file(const char* path, const void* data, size_t size, bool* exists);
bool remove_file(const char* path);
bool make_dirs(const char* path);  // true if the directory exists afterwards

void* open_library(const char* path, char* error, size_t error_size);
void* library_symbol(void* library, const char* name);
bool close_library(void* library);
// True while an image loaded from `path` is still mapped in the process.
bool library_loaded(const char* path);
const char* library_extension();  // ".so" or ".dll"

}  // namespace plat
}  // namespace ages

#endif
