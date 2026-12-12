// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ages_loader.h: shadow copies, the system registry and the two-phase hot swap
// (docs/ARCHITECTURE.md section 3). Main-thread only, except ages_loader_get.
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "ages/ages_loader.h"
#include "ages/core/blob.hpp"
#include "host.hpp"
#include "platform.hpp"

namespace plat = ages::plat;
using ages::loader::Account;
using ages::loader::HostState;

namespace {

constexpr uint32_t kMaxPlugins = 64;
constexpr uint64_t kMaxState = 0x7FFFFFF0u;

// One loaded library with its context.
struct Image {
    void* library;
    const ages_plugin_desc* desc;
    ages_plugin_ctx* ctx;
    Account* account;
    char path[plat::kMaxPath];  // the file that was opened
    bool is_copy;               // `path` is a shadow copy we own
};

}  // namespace

struct ages_loader_pending {
    ages_loader_plugin* plugin;
    Image image;
    uint64_t begin_ns;  // time spent in swap_begin
    uint32_t active;
};

struct ages_loader_plugin {
    char name[16];
    Image image;
    ages_loader_pending pending;
    uint32_t generation;  // never reset, so a reused slot still looks new to caches
    uint32_t used;
};

namespace {

// All zero at load: no static constructors.
struct Loader {
    bool ready;
    uint32_t flags;
    uint32_t config_ring;
    char staging[plat::kMaxPath];
    bool has_host;
    ages_host_api config_host;   // as passed in, for the idempotent-init check
    ages_space config_space;
    bool has_space;
    uint32_t copy_seq;
    HostState host;
    ages_loader_plugin slots[kMaxPlugins];
};
Loader g;

bool name_ok(const char* name)
{
    if (!name || !*name) return false;
    size_t n = 0;
    for (; name[n]; ++n) {
        const char c = name[n];
        if (n >= 15 || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

// Rejects pointers that are not one of our live slots.
ages_loader_plugin* checked(ages_loader_plugin* p)
{
    const uintptr_t at = reinterpret_cast<uintptr_t>(p), base = reinterpret_cast<uintptr_t>(&g.slots[0]);
    if (!g.ready || at < base || at >= base + sizeof g.slots || (at - base) % sizeof g.slots[0] != 0) return nullptr;
    return p->used ? p : nullptr;
}

ages_loader_pending* checked(ages_loader_pending* pending)
{
    if (!g.ready || !pending) return nullptr;
    for (ages_loader_plugin& slot : g.slots)
        if (pending == &slot.pending) return slot.used && slot.pending.active ? pending : nullptr;
    return nullptr;
}

ages_loader_plugin* find_slot(const char* name)
{
    for (ages_loader_plugin& slot : g.slots)
        if (slot.used && strcmp(slot.name, name) == 0) return &slot;
    return nullptr;
}

/* ---- images -------------------------------------------------------------- */

// Read the library and write it into the staging folder under a name never used before.
ages_result make_shadow_copy(const char* name, const char* source, char (&out)[plat::kMaxPath])
{
    FILE* f = plat::open_file(source, "rb");
    if (!f) {
        ages::loader::logf(&g.host, AGES_LOG_ERROR, "%s: cannot open %s", name, source);
        return AGES_ERR_NOT_FOUND;
    }
    unsigned char* data = nullptr;
    size_t size = 0, cap = 0;
    bool ok = true;
    for (;;) {
        if (size == cap) {
            cap = cap ? cap * 2 : 1u << 16;
            unsigned char* bigger = cap > kMaxState ? nullptr : static_cast<unsigned char*>(realloc(data, cap));
            if (!bigger) {
                ok = false;
                break;
            }
            data = bigger;
        }
        const size_t n = fread(data + size, 1, cap - size, f);
        size += n;
        if (n == 0) break;
    }
    ok = ok && !ferror(f);
    fclose(f);
    ages_result result = AGES_ERR_IO;
    if (ok) {
        const uint32_t hash = ages::crc32(data, size);
        for (int attempt = 0; attempt < 10000; ++attempt) {
            const int n = snprintf(out, sizeof out, "%s/%s-%u-%08x%s", g.staging, name, ++g.copy_seq, hash,
                                   plat::library_extension());
            if (n < 0 || size_t(n) >= sizeof out) break;
            bool exists = false;
            if (plat::create_new_file(out, data, size, &exists)) {
                result = AGES_OK;
                break;
            }
            if (!exists) break;  // left over from another run: take the next number
        }
    }
    free(data);
    if (result < 0) ages::loader::logf(&g.host, AGES_LOG_ERROR, "%s: cannot make a shadow copy of %s", name, source);
    return result;
}

// Close the library (after shutdown), unless `keep`. Returns 1 if the image is
// confirmed gone.
uint32_t unload_image(Image& image, bool keep = false)
{
    uint32_t gone = 0;
    if (image.library && !keep) {
        plat::close_library(image.library);
        gone = plat::library_loaded(image.path) ? 0u : 1u;
        if (gone && image.is_copy) plat::remove_file(image.path);
    }
    ages::loader::account_destroy(image.account);
    image = Image{};
    return gone;
}

// Shut down the context (if any) and report what it leaked.
uint64_t shutdown_image(const char* name, Image& image)
{
    if (image.ctx && image.desc && image.desc->shutdown) image.desc->shutdown(image.ctx);
    image.ctx = nullptr;
    if (!image.account) return 0;
    const uint64_t leaked = __atomic_load_n(&image.account->live_bytes, __ATOMIC_RELAXED);
    if (leaked)
        ages::loader::logf(&g.host, AGES_LOG_WARN, "%s: %llu bytes still allocated after shutdown", name,
                           (unsigned long long)leaked);
    return leaked;
}

void discard_image(const char* name, Image& image)
{
    shutdown_image(name, image);
    unload_image(image);
}

// Copy (if shadow copying), dlopen and fetch the descriptor.
ages_result open_image(const char* name, const char* source, Image* out, int32_t* stage)
{
    *out = Image{};
    *stage = AGES_SWAP_STAGE_COPY;
    if (g.flags & AGES_LOADER_SHADOW_COPY) {
        const ages_result r = make_shadow_copy(name, source, out->path);
        if (r < 0) return r;
        out->is_copy = true;
    } else {
        if (strlen(source) >= sizeof out->path) return AGES_ERR_INVALID_ARG;
        strcpy(out->path, source);
    }

    *stage = AGES_SWAP_STAGE_OPEN;
    char error[256] = {};
    out->library = plat::open_library(out->path, error, sizeof error);
    if (!out->library) {
        ages::loader::logf(&g.host, AGES_LOG_ERROR, "%s: %s", name, error);
        if (out->is_copy) plat::remove_file(out->path);
        return AGES_ERR_IO;
    }
    void* symbol = plat::library_symbol(out->library, AGES_PLUGIN_ENTRY_SYMBOL);
    if (!symbol) {
        ages::loader::logf(&g.host, AGES_LOG_ERROR, "%s: no %s in %s", name, AGES_PLUGIN_ENTRY_SYMBOL, source);
        unload_image(*out);
        return AGES_ERR_NOT_FOUND;
    }
    ages_plugin_get_fn entry;
    memcpy(&entry, &symbol, sizeof entry);

    *stage = AGES_SWAP_STAGE_PREFLIGHT;
    out->desc = entry(AGES_ABI_MAJOR);
    if (!out->desc) {
        ages::loader::logf(&g.host, AGES_LOG_ERROR, "%s: library does not serve ABI major %u", name, AGES_ABI_MAJOR);
        unload_image(*out);
        return AGES_ERR_VERSION;
    }
    return AGES_OK;
}

// Checks every image must pass before its init is called.
ages_result check_desc(const char* name, const ages_plugin_desc* d)
{
    const char* why = nullptr;
    ages_result r = AGES_ERR_VERSION;
    if (d->size < sizeof(ages_plugin_desc) || d->version != AGES_PLUGIN_DESC_VERSION) why = "descriptor version";
    else if (d->abi_major != AGES_ABI_MAJOR) why = "ABI major";
    else if (!d->name || strcmp(d->name, name) != 0) why = "system name", r = AGES_ERR_INVALID_ARG;
    else if (!d->init || !d->shutdown) why = "missing init/shutdown", r = AGES_ERR_INVALID_ARG;
    else if ((d->capabilities & AGES_CAP_STATE_SAVE) && (!d->state_save || !d->state_load))
        why = "missing state functions", r = AGES_ERR_INVALID_ARG;
    if (!why) return AGES_OK;
    ages::loader::logf(&g.host, AGES_LOG_ERROR, "%s: preflight failed: %s", name, why);
    return r;
}

ages_result init_image(const char* name, Image* image)
{
    image->account = ages::loader::account_create(&g.host);
    if (!image->account) return AGES_ERR_OUT_OF_MEMORY;
    ages_plugin_ctx* ctx = nullptr;
    ages_result r = image->desc->init(&image->account->api, &ctx);
    if (r >= 0 && !ctx) r = AGES_ERR_INTERNAL;
    if (r < 0) {
        ages::loader::logf(&g.host, AGES_LOG_ERROR, "%s: init failed (%d)", name, r);
        const uint64_t leaked = __atomic_load_n(&image->account->live_bytes, __ATOMIC_RELAXED);
        if (leaked)
            ages::loader::logf(&g.host, AGES_LOG_WARN, "%s: failed init leaked %llu bytes", name,
                               (unsigned long long)leaked);
        return r;
    }
    image->ctx = ctx;
    return AGES_OK;
}

void fill_binding(ages_loader_binding* out, const Image& image, uint32_t generation)
{
    out->size = sizeof *out;
    out->generation = generation;
    out->desc = image.desc;
    out->ctx = image.ctx;
    out->api = image.desc->api;
}

/* ---- the state buffer ---------------------------------------------------- */

struct StateBuffer {
    unsigned char* data;
    uint64_t size, cap;
};

ages_result AGES_CALL state_write(void* user, const void* data, uint64_t size)
{
    StateBuffer* b = static_cast<StateBuffer*>(user);
    if (!data && size) return AGES_ERR_INVALID_ARG;
    if (size > kMaxState - b->size) return AGES_ERR_OUT_OF_MEMORY;
    if (b->size + size > b->cap) {
        uint64_t cap = b->cap ? b->cap : 4096;
        while (cap < b->size + size) cap *= 2;
        unsigned char* bigger = static_cast<unsigned char*>(realloc(b->data, size_t(cap)));
        if (!bigger) return AGES_ERR_OUT_OF_MEMORY;
        b->data = bigger;
        b->cap = cap;
    }
    if (size) memcpy(b->data + b->size, data, size_t(size));
    b->size += size;
    return AGES_OK;
}

void report_init(ages_swap_report* report, const ages_loader_plugin* p)
{
    memset(report, 0, sizeof *report);
    report->size = sizeof *report;
    report->version = AGES_SWAP_REPORT_VERSION;
    if (p) {
        report->generation = p->generation;
        report->old_schema = p->image.desc->state_schema;
    }
}

ages_result report_fail(ages_swap_report* report, ages_result result)
{
    report->result = result;
    return result;
}

bool same_config(const ages_loader_config* c)
{
    const char* staging = c->staging_dir ? c->staging_dir : "";
    if (c->flags != g.flags || c->log_ring_capacity != g.config_ring || strcmp(staging, g.staging) != 0) return false;
    if ((c->host != nullptr) != g.has_host) return false;
    if (!c->host) return true;
    ages_host_api now = {};
    memcpy(&now, c->host, c->host->size < sizeof now ? c->host->size : sizeof now);
    if ((now.space != nullptr) != g.has_space) return false;
    if (now.space && memcmp(now.space, &g.config_space, sizeof g.config_space) != 0) return false;
    now.space = nullptr;  // a reloaded host may keep an equal space at a new address
    ages_host_api before = g.config_host;
    before.space = nullptr;
    return memcmp(&now, &before, sizeof now) == 0;
}

}  // namespace

/* ---- exported functions --------------------------------------------------- */

AGES_LOADER_API uint32_t AGES_CALL ages_loader_version(void) { return AGES_LOADER_VERSION; }

AGES_LOADER_API const char* AGES_CALL ages_loader_about(void)
{
    return "AGES (Awesome Game Engine Systems) 0.1.0-experimental. "
           "Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games. "
           "Parts are derived from Unreal Engine source and are licensed under the Unreal Engine EULA; "
           "AGES's own code is MIT. No representations or warranties are made about the Unreal Engine technology.";
}

AGES_LOADER_API ages_result AGES_CALL ages_loader_init(const ages_loader_config* config)
{
    if (!config || config->size < sizeof *config) return AGES_ERR_INVALID_ARG;
    if (config->version != AGES_LOADER_CONFIG_VERSION) return AGES_ERR_VERSION;
    if (g.ready) return same_config(config) ? AGES_OK : AGES_ERR_STATE;

    const char* staging = config->staging_dir ? config->staging_dir : "";
    // Leave room for "/<name>-<seq>-<hash8>.<ext>".
    if (strlen(staging) >= plat::kMaxPath - 64) return AGES_ERR_INVALID_ARG;
    if (config->flags & ~(AGES_LOADER_SHADOW_COPY | AGES_LOADER_KEEP_OLD_IMAGES | AGES_LOADER_DUMP_STATE))
        return AGES_ERR_INVALID_ARG;
    if (config->flags & (AGES_LOADER_SHADOW_COPY | AGES_LOADER_DUMP_STATE)) {
        if (!*staging) return AGES_ERR_INVALID_ARG;
        if (!plat::make_dirs(staging)) return AGES_ERR_IO;
    }
    const ages_result r = ages::loader::host_state_init(&g.host, config->host, config->log_ring_capacity);
    if (r < 0) return r;
    strcpy(g.staging, staging);
    g.flags = config->flags;
    g.config_ring = config->log_ring_capacity;
    g.has_host = config->host != nullptr;
    if (config->host) {
        const uint32_t n = config->host->size < sizeof g.config_host ? config->host->size : sizeof g.config_host;
        memcpy(&g.config_host, config->host, n);
        g.has_space = g.config_host.space != nullptr;
        if (g.has_space) g.config_space = g.host.space;
    }
    g.ready = true;
    return AGES_OK;
}

AGES_LOADER_API ages_result AGES_CALL ages_loader_set_parallel(const ages_loader_parallel* parallel)
{
    if (!g.ready) return AGES_ERR_STATE;
    if (parallel) {
        if (parallel->size < sizeof *parallel || !parallel->parallel_for || !parallel->worker_count)
            return AGES_ERR_INVALID_ARG;
        if (parallel->version != AGES_LOADER_PARALLEL_VERSION) return AGES_ERR_VERSION;
    }
    ages::loader::host_state_set_parallel(&g.host, parallel);
    for (ages_loader_plugin& s : g.slots) {
        if (!s.used) continue;
        s.image.account->api.flags = g.host.parallel.flags;
        if (s.pending.active) s.pending.image.account->api.flags = g.host.parallel.flags;
    }
    return AGES_OK;
}

AGES_LOADER_API ages_result AGES_CALL ages_loader_open(const char* name, const char* utf8_path,
                                                       ages_loader_plugin** out)
{
    if (out) *out = nullptr;
    if (!g.ready) return AGES_ERR_STATE;
    if (!name_ok(name) || !utf8_path || !out) return AGES_ERR_INVALID_ARG;
    if (find_slot(name)) {
        ages::loader::logf(&g.host, AGES_LOG_ERROR, "%s: already open (use ages_loader_find)", name);
        return AGES_ERR_STATE;
    }
    ages_loader_plugin* slot = nullptr;
    for (ages_loader_plugin& s : g.slots)
        if (!s.used) {
            slot = &s;
            break;
        }
    if (!slot) return AGES_ERR_STATE;

    Image image;
    int32_t stage = 0;
    ages_result r = open_image(name, utf8_path, &image, &stage);
    if (r < 0) return r;
    r = check_desc(name, image.desc);
    if (r >= 0) r = init_image(name, &image);
    if (r < 0) {
        unload_image(image);
        return r;
    }
    memset(slot->name, 0, sizeof slot->name);
    strcpy(slot->name, name);
    slot->image = image;
    slot->pending = ages_loader_pending{};
    slot->pending.plugin = slot;
    ++slot->generation;
    slot->used = 1;
    *out = slot;
    return AGES_OK;
}

AGES_LOADER_API ages_result AGES_CALL ages_loader_find(const char* name, ages_loader_plugin** out)
{
    if (out) *out = nullptr;
    if (!g.ready) return AGES_ERR_STATE;
    if (!name || !out) return AGES_ERR_INVALID_ARG;
    ages_loader_plugin* slot = find_slot(name);
    if (!slot) return AGES_ERR_NOT_FOUND;
    *out = slot;
    return AGES_OK;
}

AGES_LOADER_API ages_result AGES_CALL ages_loader_get(ages_loader_plugin* p, ages_loader_binding* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    ages_loader_plugin* slot = checked(p);
    if (!slot) return AGES_ERR_INVALID_HANDLE;
    fill_binding(out, slot->image, slot->generation);
    return AGES_OK;
}

AGES_LOADER_API ages_result AGES_CALL ages_loader_stats_get(ages_loader_plugin* p, ages_loader_stats* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    ages_loader_plugin* slot = checked(p);
    if (!slot) return AGES_ERR_INVALID_HANDLE;
    const Account* a = slot->image.account;
    memset(out, 0, sizeof *out);
    out->size = sizeof *out;
    out->version = 1;
    out->live_bytes = __atomic_load_n(&a->live_bytes, __ATOMIC_RELAXED);
    out->live_allocs = __atomic_load_n(&a->live_allocs, __ATOMIC_RELAXED);
    out->peak_bytes = __atomic_load_n(&a->peak_bytes, __ATOMIC_RELAXED);
    out->generation = slot->generation;
    return AGES_OK;
}

AGES_LOADER_API ages_result AGES_CALL ages_loader_close(ages_loader_plugin* p)
{
    ages_loader_plugin* slot = checked(p);
    if (!slot) return AGES_ERR_INVALID_HANDLE;
    if (slot->pending.active) ages_loader_swap_abort(&slot->pending);
    shutdown_image(slot->name, slot->image);
    unload_image(slot->image);
    slot->used = 0;
    memset(slot->name, 0, sizeof slot->name);
    return AGES_OK;
}

AGES_LOADER_API ages_result AGES_CALL ages_loader_swap_begin(ages_loader_plugin* p, const char* utf8_new_path,
                                                             ages_loader_pending** out_pending,
                                                             ages_loader_binding* out_new, ages_swap_report* report)
{
    ages_swap_report local;
    if (!report) report = &local;
    if (out_pending) *out_pending = nullptr;
    ages_loader_plugin* slot = checked(p);
    report_init(report, slot);
    if (!slot) return report_fail(report, AGES_ERR_INVALID_HANDLE);
    if (!utf8_new_path || !out_pending) return report_fail(report, AGES_ERR_INVALID_ARG);
    if (slot->pending.active) return report_fail(report, AGES_ERR_STATE);

    const uint64_t start = plat::monotonic_ns();
    report->stage = AGES_SWAP_STAGE_COPY;
    if (!(g.flags & AGES_LOADER_SHADOW_COPY)) {
        ages::loader::logf(&g.host, AGES_LOG_ERROR, "%s: hot swap needs AGES_LOADER_SHADOW_COPY", slot->name);
        return report_fail(report, AGES_ERR_STATE);
    }
    Image image;
    ages_result r = open_image(slot->name, utf8_new_path, &image, &report->stage);
    if (r >= 0) {
        report->new_schema = image.desc->state_schema;
        const ages_plugin_desc* now = slot->image.desc;
        const ages_plugin_desc* next = image.desc;
        r = check_desc(slot->name, next);
        if (r >= 0) {
            const char* why = nullptr;
            if (next->api_major != now->api_major) why = "system API major changed", r = AGES_ERR_VERSION;
            else if (now->state_schema < next->state_schema_min || now->state_schema > next->state_schema)
                why = "cannot load the current state schema", r = AGES_ERR_VERSION;
            else if (!(now->capabilities & next->capabilities & AGES_CAP_STATE_SAVE))
                why = "no AGES_CAP_STATE_SAVE", r = AGES_ERR_UNSUPPORTED;
            if (why)
                ages::loader::logf(&g.host, AGES_LOG_ERROR, "%s: preflight failed: %s", slot->name, why);
        }
        if (r >= 0) {
            report->stage = AGES_SWAP_STAGE_INIT;
            r = init_image(slot->name, &image);
        }
        if (r < 0) unload_image(image);
    }
    report->elapsed_ns = plat::monotonic_ns() - start;
    if (r < 0) return report_fail(report, r);

    slot->pending.image = image;
    slot->pending.begin_ns = report->elapsed_ns;
    slot->pending.active = 1;
    *out_pending = &slot->pending;
    if (out_new) fill_binding(out_new, image, slot->generation + 1);
    report->result = AGES_OK;
    return AGES_OK;
}

AGES_LOADER_API ages_result AGES_CALL ages_loader_swap_commit(ages_loader_pending* pending, ages_swap_report* report)
{
    ages_swap_report local;
    if (!report) report = &local;
    if (!checked(pending)) {
        report_init(report, nullptr);
        return report_fail(report, AGES_ERR_INVALID_HANDLE);
    }
    ages_loader_plugin* slot = pending->plugin;
    Image& old_image = slot->image;
    Image new_image = pending->image;
    report_init(report, slot);
    report->new_schema = new_image.desc->state_schema;
    const uint64_t start = plat::monotonic_ns();
    const uint64_t begin_ns = pending->begin_ns;
    pending->active = 0;  // consumed whatever happens
    pending->image = Image{};

    StateBuffer state = {};
    const ages_writer writer = {&state, state_write};
    report->stage = AGES_SWAP_STAGE_SAVE;
    ages_result r = old_image.desc->state_save(old_image.ctx, &writer);
    if (r >= 0) {
        report->state_bytes = state.size;
        if (g.flags & AGES_LOADER_DUMP_STATE) {
            char path[plat::kMaxPath];
            const int n = snprintf(path, sizeof path, "%s/%s-gen%u.agst", g.staging, slot->name, slot->generation);
            if (n > 0 && size_t(n) < sizeof path &&
                g.host.base.write_file(g.host.base.user, path, state.data, state.size) < 0)
                ages::loader::logf(&g.host, AGES_LOG_WARN, "%s: cannot dump state to %s", slot->name, path);
        }
        report->stage = AGES_SWAP_STAGE_LOAD_STATE;
        r = new_image.desc->state_load(new_image.ctx, state.data, state.size);
    }
    free(state.data);

    if (r < 0) {
        ages::loader::logf(&g.host, AGES_LOG_ERROR, "%s: swap rolled back at stage %d (%d)", slot->name,
                           report->stage, r);
        discard_image(slot->name, new_image);
        report->elapsed_ns = begin_ns + (plat::monotonic_ns() - start);
        return report_fail(report, r);
    }

    report->stage = AGES_SWAP_STAGE_DONE;
    report->old_leaked_bytes = shutdown_image(slot->name, old_image);
    const bool keep = (g.flags & AGES_LOADER_KEEP_OLD_IMAGES) != 0;
    report->old_unloaded = unload_image(old_image, keep);
    if (!report->old_unloaded && !keep)
        ages::loader::logf(&g.host, AGES_LOG_WARN, "%s: the old image is still loaded", slot->name);
    slot->image = new_image;
    report->generation = ++slot->generation;
    report->elapsed_ns = begin_ns + (plat::monotonic_ns() - start);
    report->result = AGES_OK;
    return AGES_OK;
}

AGES_LOADER_API void AGES_CALL ages_loader_swap_abort(ages_loader_pending* pending)
{
    if (!checked(pending)) return;
    discard_image(pending->plugin->name, pending->image);
    pending->active = 0;
}

AGES_LOADER_API uint32_t AGES_CALL ages_loader_drain_log(ages_log_record* out, uint32_t max)
{
    return g.ready ? ages::loader::drain_log(&g.host, out, max) : 0u;
}
