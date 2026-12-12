// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "platform.hpp"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#include <malloc.h>
#include <sys/stat.h>
#include <windows.h>
#else
#include <dlfcn.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#endif

namespace ages {
namespace plat {

void lock(SpinLock& l)
{
    while (__atomic_test_and_set(&l.flag, __ATOMIC_ACQUIRE)) {
#if defined(_WIN32)
        SwitchToThread();
#else
        sched_yield();
#endif
    }
}
void unlock(SpinLock& l) { __atomic_clear(&l.flag, __ATOMIC_RELEASE); }

#if defined(_WIN32)

namespace {
bool widen(const char* utf8, wchar_t (&out)[kMaxPath])
{
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, out, int(kMaxPath)) > 0;
}
}  // namespace

void* aligned_alloc_bytes(size_t size, size_t align) { return _aligned_malloc(size, align); }
void aligned_free_bytes(void* ptr) { _aligned_free(ptr); }

uint64_t monotonic_ns()
{
    LARGE_INTEGER freq, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    const uint64_t f = uint64_t(freq.QuadPart), t = uint64_t(now.QuadPart);
    return t / f * 1000000000ull + t % f * 1000000000ull / f;
}

FILE* open_file(const char* path, const char* mode)
{
    wchar_t wpath[kMaxPath], wmode[kMaxPath];
    if (!widen(path, wpath) || !widen(mode, wmode)) return nullptr;
    return _wfopen(wpath, wmode);
}

bool create_new_file(const char* path, const void* data, size_t size, bool* exists)
{
    *exists = false;
    wchar_t wpath[kMaxPath];
    if (!widen(path, wpath)) return false;
    HANDLE file = CreateFileW(wpath, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        *exists = GetLastError() == ERROR_FILE_EXISTS;
        return false;
    }
    bool ok = true;
    const char* p = static_cast<const char*>(data);
    while (ok && size > 0) {
        const DWORD chunk = size > (1u << 28) ? (1u << 28) : DWORD(size);
        DWORD written = 0;
        ok = WriteFile(file, p, chunk, &written, nullptr) && written == chunk;
        p += chunk;
        size -= chunk;
    }
    ok = CloseHandle(file) && ok;
    if (!ok) DeleteFileW(wpath);
    return ok;
}

bool remove_file(const char* path)
{
    wchar_t wpath[kMaxPath];
    return widen(path, wpath) && DeleteFileW(wpath);
}

bool make_dirs(const char* path)
{
    wchar_t wpath[kMaxPath];
    if (!widen(path, wpath)) return false;
    for (wchar_t* p = wpath + 1; *p; ++p) {
        if (*p == L'/' || *p == L'\\') {
            const wchar_t c = *p;
            *p = 0;
            CreateDirectoryW(wpath, nullptr);
            *p = c;
        }
    }
    CreateDirectoryW(wpath, nullptr);
    const DWORD attr = GetFileAttributesW(wpath);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

void* open_library(const char* path, char* error, size_t error_size)
{
    wchar_t wpath[kMaxPath];
    if (!widen(path, wpath)) {
        snprintf(error, error_size, "path is not valid UTF-8");
        return nullptr;
    }
    for (wchar_t* p = wpath; *p; ++p)
        if (*p == L'/') *p = L'\\';  // LoadLibrary wants backslashes
    HMODULE module = LoadLibraryW(wpath);
    if (!module) snprintf(error, error_size, "LoadLibrary failed, error %lu", (unsigned long)GetLastError());
    return module;
}

void* library_symbol(void* library, const char* name)
{
    FARPROC proc = GetProcAddress(static_cast<HMODULE>(library), name);
    void* out = nullptr;
    memcpy(&out, &proc, sizeof out);
    return out;
}

bool close_library(void* library) { return FreeLibrary(static_cast<HMODULE>(library)) != 0; }

bool library_loaded(const char* path)
{
    wchar_t wpath[kMaxPath];
    if (!widen(path, wpath)) return false;
    for (wchar_t* p = wpath; *p; ++p)
        if (*p == L'/') *p = L'\\';
    return GetModuleHandleW(wpath) != nullptr;
}

const char* library_extension() { return ".dll"; }

#else

void* aligned_alloc_bytes(size_t size, size_t align)
{
    void* p = nullptr;
    return posix_memalign(&p, align < sizeof(void*) ? sizeof(void*) : align, size) == 0 ? p : nullptr;
}
void aligned_free_bytes(void* ptr) { ::free(ptr); }

uint64_t monotonic_ns()
{
    timespec ts = {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec);
}

FILE* open_file(const char* path, const char* mode) { return fopen(path, mode); }

bool create_new_file(const char* path, const void* data, size_t size, bool* exists)
{
    *exists = false;
    const int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0755);
    if (fd < 0) {
        *exists = errno == EEXIST;
        return false;
    }
    const char* p = static_cast<const char*>(data);
    bool ok = true;
    while (size > 0) {
        const ssize_t n = write(fd, p, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            ok = false;
            break;
        }
        p += n;
        size -= size_t(n);
    }
    ok = close(fd) == 0 && ok;
    if (!ok) unlink(path);
    return ok;
}

bool remove_file(const char* path) { return unlink(path) == 0; }

bool make_dirs(const char* path)
{
    char buf[kMaxPath];
    const size_t n = strlen(path);
    if (n == 0 || n >= sizeof buf) return false;
    memcpy(buf, path, n + 1);
    for (char* p = buf + 1; *p; ++p) {
        if (*p == '/') {
            *p = 0;
            mkdir(buf, 0755);
            *p = '/';
        }
    }
    mkdir(buf, 0755);
    struct stat st;
    return stat(buf, &st) == 0 && S_ISDIR(st.st_mode);
}

void* open_library(const char* path, char* error, size_t error_size)
{
    // A name without a slash would search the system paths instead of the file.
    char local[kMaxPath];
    if (!strchr(path, '/')) {
        snprintf(local, sizeof local, "./%s", path);
        path = local;
    }
    void* library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        const char* why = dlerror();
        snprintf(error, error_size, "%s", why ? why : "dlopen failed");
    }
    return library;
}

void* library_symbol(void* library, const char* name) { return dlsym(library, name); }
bool close_library(void* library) { return dlclose(library) == 0; }

bool library_loaded(const char* path)
{
    char local[kMaxPath];
    if (!strchr(path, '/')) {
        snprintf(local, sizeof local, "./%s", path);
        path = local;
    }
    void* library = dlopen(path, RTLD_NOLOAD | RTLD_LAZY);
    if (!library) return false;
    dlclose(library);  // drop the reference RTLD_NOLOAD added
    return true;
}

const char* library_extension() { return ".so"; }

#endif

}  // namespace plat
}  // namespace ages
