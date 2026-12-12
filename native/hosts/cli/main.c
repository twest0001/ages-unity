/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT */
/* ages_host_cli: runs the system libraries through ages_loader with no engine,
 * and checks that hot-swapping them changes nothing.
 *
 *   ages_host_cli list
 *   ages_host_cli run <lib | scenario> [--frames N]
 *   ages_host_cli swaptest <name> <libA> <libB> [--frames N] [--every K]
 *
 * Common options: --with name=path, --staging DIR, --workers N, --verbose.
 * --workers sizes the parallel_for pool (default: up to 4; 1 = serial).
 * A <lib> that is not a file is looked up beside this program: "v2" means
 * libages_<name>_v2, and "v1" means libages_<name>. "run <scenario>" runs its
 * system's library from beside this program. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#include <windows.h>
#define LIB_PREFIX "ages_"
#define LIB_EXT ".dll"
#else
#include <sys/stat.h>
#include <unistd.h>
#define LIB_PREFIX "libages_"
#define LIB_EXT ".so"
#endif

#include "parallel.h"
#include "scenarios.h"

#define PATH_CAP 1024
#define MAX_WITH 16

typedef struct options {
    uint32_t frames;
    uint32_t every;
    uint32_t workers;
    const char* staging;
    const char* with_name[MAX_WITH];
    const char* with_path[MAX_WITH];
    int with_count;
    int verbose;
    char exe_dir[PATH_CAP];
    ages_space space;
} options;

void ages_cli_trace(ages_cli_env* env, const void* data, uint64_t size)
{
    const uint8_t* p = (const uint8_t*)data;
    uint64_t h = env->trace;
    for (uint64_t i = 0; i < size; ++i) h = (h ^ p[i]) * 1099511628211ull;
    env->trace = h;
}

static void print_log(const options* opt)
{
    ages_log_record records[32];
    uint32_t n;
    while ((n = ages_loader_drain_log(records, 32)) > 0)
        for (uint32_t i = 0; i < n; ++i)
            if (opt->verbose || records[i].level >= AGES_LOG_WARN)
                fprintf(stderr, "  [%s] %s: %s\n",
                        records[i].level >= AGES_LOG_ERROR ? "error" : records[i].level >= AGES_LOG_WARN ? "warn" : "info",
                        records[i].system, records[i].message);
}

/* By scenario name, else the first scenario of the system called `name`. */
static const ages_cli_scenario* find_scenario(const char* name)
{
    /* A second scenario of one system goes by its file stem (scenarios_<stem>.c). */
    for (uint32_t i = 0; i < ages_cli_scenario_count(); ++i)
        if (strcmp(ages_cli_scenario_file(i), name) == 0 && strcmp(ages_cli_scenario_at(i)->system, name) != 0)
            return ages_cli_scenario_at(i);
    for (uint32_t i = 0; i < ages_cli_scenario_count(); ++i)
        if (strcmp(ages_cli_scenario_at(i)->system, name) == 0) return ages_cli_scenario_at(i);
    return 0;
}

/* "libages_counter_v2.so" belongs to the scenario "counter" (longest match). */
static const ages_cli_scenario* scenario_for_file(const char* path)
{
    const char* base = path;
    for (const char* p = path; *p; ++p)
        if (*p == '/' || *p == '\\') base = p + 1;
    if (strncmp(base, LIB_PREFIX, strlen(LIB_PREFIX)) != 0) return 0;
    base += strlen(LIB_PREFIX);
    const ages_cli_scenario* best = 0;
    size_t best_len = 0;
    for (uint32_t i = 0; i < ages_cli_scenario_count(); ++i) {
        const char* name = ages_cli_scenario_at(i)->system;
        const size_t n = strlen(name);
        if (n > best_len && strncmp(base, name, n) == 0 && (base[n] == '.' || base[n] == '_')) {
            best = ages_cli_scenario_at(i);
            best_len = n;
        }
    }
    return best;
}

static int file_exists(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (f) fclose(f);
    return f != 0;
}

static const char* resolve_lib(const options* opt, const char* name, const char* arg, char (*out)[PATH_CAP])
{
    if (file_exists(arg)) return arg;
    int len = snprintf(*out, PATH_CAP, "%s/" LIB_PREFIX "%s_%s" LIB_EXT, opt->exe_dir, name, arg);
    if (len > 0 && len < PATH_CAP && file_exists(*out)) return *out;
    if (strcmp(arg, "v1") == 0) {
        len = snprintf(*out, PATH_CAP, "%s/" LIB_PREFIX "%s" LIB_EXT, opt->exe_dir, name);
        if (len > 0 && len < PATH_CAP && file_exists(*out)) return *out;
    }
    return arg; /* let the loader report it */
}

/* ---- one run of a scenario ------------------------------------------------ */

typedef struct run {
    const ages_cli_scenario* scenario;
    ages_loader_plugin* plugin;
    ages_loader_plugin* companions[MAX_WITH];
    int companion_count;
    ages_cli_env env;
    void* state;
} run;

static void run_close(run* r, const options* opt)
{
    if (r->state && r->scenario->teardown) r->scenario->teardown(&r->env, r->state);
    free(r->state);
    if (r->plugin) ages_loader_close(r->plugin);
    for (int i = r->companion_count - 1; i >= 0; --i) ages_loader_close(r->companions[i]);
    print_log(opt);
    memset(r, 0, sizeof *r);
}

static ages_result run_open(run* r, const options* opt, const ages_cli_scenario* scenario, const char* path)
{
    memset(r, 0, sizeof *r);
    r->scenario = scenario;
    r->env.space = &opt->space;
    r->env.trace = 14695981039346656037ull;

    for (const char* const* c = scenario->companions; c && *c && r->companion_count < MAX_WITH; ++c) {
        char sibling[PATH_CAP];
        const char* lib = 0;
        for (int i = 0; i < opt->with_count; ++i)
            if (strcmp(opt->with_name[i], *c) == 0) lib = opt->with_path[i];
        if (!lib) {
            const char* slash = path + strlen(path);
            while (slash > path && slash[-1] != '/' && slash[-1] != '\\') --slash;
            const int len = snprintf(sibling, sizeof sibling, "%.*s" LIB_PREFIX "%s" LIB_EXT, (int)(slash - path),
                                     path, *c);
            lib = len > 0 && len < PATH_CAP ? sibling : *c;
        }
        const ages_result res = ages_loader_open(*c, lib, &r->companions[r->companion_count]);
        if (res < 0) {
            fprintf(stderr, "cannot open companion %s from %s (%d)\n", *c, lib, (int)res);
            return res;
        }
        ++r->companion_count;
    }

    ages_result res = ages_loader_open(scenario->system, path, &r->plugin);
    if (res < 0) {
        fprintf(stderr, "cannot open %s from %s (%d)\n", scenario->system, path, (int)res);
        return res;
    }
    r->state = calloc(1, scenario->state_size ? (size_t)scenario->state_size : 1);
    if (!r->state) return AGES_ERR_OUT_OF_MEMORY;
    res = ages_loader_get(r->plugin, &r->env.system);
    if (res >= 0 && scenario->assets) res = scenario->assets(&r->env, r->state, &r->env.system);
    if (res >= 0) res = scenario->setup(&r->env, r->state);
    print_log(opt);
    return res;
}

static ages_result run_frame(run* r, const options* opt, uint32_t frame)
{
    ages_result res = ages_loader_get(r->plugin, &r->env.system);
    if (res < 0) return res;
    r->env.frame = frame;
    res = r->scenario->frame(&r->env, r->state);
    print_log(opt);
    if (res < 0) fprintf(stderr, "frame %u failed (%d)\n", frame, (int)res);
    return res;
}

/* ---- hashing the final state ---------------------------------------------- */

typedef struct hasher {
    uint64_t hash, bytes;
} hasher;

static ages_result AGES_CALL hash_write(void* user, const void* data, uint64_t size)
{
    hasher* h = (hasher*)user;
    const uint8_t* p = (const uint8_t*)data;
    for (uint64_t i = 0; i < size; ++i) h->hash = (h->hash ^ p[i]) * 1099511628211ull;
    h->bytes += size;
    return AGES_OK;
}

static ages_result hash_plugin(ages_loader_plugin* p, hasher* h)
{
    ages_loader_binding b;
    ages_result r = ages_loader_get(p, &b);
    if (r < 0) return r;
    if (!(b.desc->capabilities & AGES_CAP_STATE_SAVE)) return AGES_OK;
    const ages_writer w = {h, hash_write};
    return b.desc->state_save(b.ctx, &w);
}

static ages_result hash_state(run* r, hasher* h)
{
    h->hash = 14695981039346656037ull;
    h->bytes = 0;
    ages_result res = hash_plugin(r->plugin, h);
    for (int i = 0; res >= 0 && i < r->companion_count; ++i) res = hash_plugin(r->companions[i], h);
    return res;
}

/* ---- commands -------------------------------------------------------------- */

static int cmd_run(const options* opt, const char* path)
{
    const ages_cli_scenario* scenario = scenario_for_file(path);
    char buf[PATH_CAP];
    /* `run <scenario>`: its system's library, beside this program. */
    if (!scenario && !file_exists(path) && (scenario = find_scenario(path)) != 0)
        path = resolve_lib(opt, scenario->system, "v1", &buf);
    if (!scenario) {
        fprintf(stderr, "no scenario for %s (see: ages_host_cli list)\n", path);
        return 1;
    }
    run r;
    ages_result res = run_open(&r, opt, scenario, path);
    for (uint32_t f = 0; res >= 0 && f < opt->frames; ++f) res = run_frame(&r, opt, f);
    hasher h = {0, 0};
    if (res >= 0) res = hash_state(&r, &h);
    if (res >= 0)
        printf("run %s: %u frames, state %llu bytes, hash %016llx, trace %016llx\n", scenario->system, opt->frames,
               (unsigned long long)h.bytes, (unsigned long long)h.hash, (unsigned long long)r.env.trace);
    run_close(&r, opt);
    return res < 0;
}

typedef struct swap_totals {
    uint32_t swaps, upgrades, same_schema, refused_downgrades;
    uint64_t ns, max_ns;
} swap_totals;

/* Swap to `target`; a downgrade of the state schema is expected to be refused,
 * and then `current` is reloaded instead. Returns 0 on success. */
static int do_swap(run* r, const options* opt, const char* target, const char** current, swap_totals* totals)
{
    ages_loader_pending* pending = 0;
    ages_loader_binding next;
    ages_swap_report report;
    const uint32_t generation = r->env.system.generation;
    ages_result res = ages_loader_swap_begin(r->plugin, target, &pending, &next, &report);
    if (res == AGES_ERR_VERSION && report.stage == AGES_SWAP_STAGE_PREFLIGHT && report.new_schema < report.old_schema) {
        ++totals->refused_downgrades;
        ages_log_record skipped[32];
        while (ages_loader_drain_log(skipped, 32) > 0) {} /* the refusal is expected: keep the output quiet */
        target = *current;
        res = ages_loader_swap_begin(r->plugin, target, &pending, &next, &report);
    }
    if (res < 0) {
        print_log(opt);
        fprintf(stderr, "swap_begin failed: result %d, stage %d\n", (int)res, report.stage);
        return 1;
    }
    if (r->scenario->assets) {
        res = r->scenario->assets(&r->env, r->state, &next);
        if (res < 0) {
            fprintf(stderr, "asset re-registration failed (%d)\n", (int)res);
            ages_loader_swap_abort(pending);
            return 1;
        }
    }
    res = ages_loader_swap_commit(pending, &report);
    print_log(opt);
    if (res < 0 || report.generation != generation + 1 || report.old_unloaded != 1 || report.old_leaked_bytes != 0) {
        fprintf(stderr, "swap failed: result %d, stage %d, old_unloaded %u, old_leaked_bytes %llu\n", (int)res,
                report.stage, report.old_unloaded, (unsigned long long)report.old_leaked_bytes);
        return 1;
    }
    *current = target;
    ++totals->swaps;
    if (report.new_schema > report.old_schema) ++totals->upgrades;
    else ++totals->same_schema;
    totals->ns += report.elapsed_ns;
    if (report.elapsed_ns > totals->max_ns) totals->max_ns = report.elapsed_ns;
    return 0;
}

static int cmd_swaptest(const options* opt, const char* name, const char* arg_a, const char* arg_b)
{
    const ages_cli_scenario* scenario = find_scenario(name);
    if (!scenario) {
        fprintf(stderr, "no scenario for %s (see: ages_host_cli list)\n", name);
        return 1;
    }
    char buf_a[PATH_CAP], buf_b[PATH_CAP];
    const char* a = resolve_lib(opt, scenario->system, arg_a, &buf_a);
    const char* b = resolve_lib(opt, scenario->system, arg_b, &buf_b);

    /* Reference: libB from start to end, no swaps (it can write the newest schema). */
    run r;
    hasher expected = {0, 0}, got = {0, 0};
    uint64_t expected_trace = 0, got_trace = 0;
    ages_result res = run_open(&r, opt, scenario, b);
    for (uint32_t f = 0; res >= 0 && f < opt->frames; ++f) res = run_frame(&r, opt, f);
    if (res >= 0) res = hash_state(&r, &expected);
    expected_trace = r.env.trace;
    run_close(&r, opt);
    if (res < 0) return 1;

    /* Start on libA and swap every K frames, alternating B, A, B, ... */
    swap_totals totals = {0, 0, 0, 0, 0, 0};
    const char* current = a;
    int failed = 0;
    res = run_open(&r, opt, scenario, a);
    uint32_t turn = 0;
    for (uint32_t f = 0; res >= 0 && !failed && f < opt->frames; ++f) {
        if (f > 0 && f % opt->every == 0) failed = do_swap(&r, opt, (turn++ % 2 == 0) ? b : a, &current, &totals);
        if (!failed) res = run_frame(&r, opt, f);
    }
    if (res >= 0 && !failed) res = hash_state(&r, &got);
    got_trace = r.env.trace;
    run_close(&r, opt);
    if (res < 0 || failed) return 1;

    const int same = expected.hash == got.hash && expected.bytes == got.bytes && expected_trace == got_trace;
    printf("swaptest %s: %u frames, %u swaps (%u upgrading the schema, %u same schema, %u downgrades refused)\n", name,
           opt->frames, totals.swaps, totals.upgrades, totals.same_schema, totals.refused_downgrades);
    printf("  every swap: old_unloaded 1, old_leaked_bytes 0\n");
    printf("  swap time: mean %.2f ms, max %.2f ms\n", totals.swaps ? (double)totals.ns / totals.swaps / 1e6 : 0.0,
           (double)totals.max_ns / 1e6);
    printf("  no-swap : state %llu bytes, hash %016llx, trace %016llx\n", (unsigned long long)expected.bytes,
           (unsigned long long)expected.hash, (unsigned long long)expected_trace);
    printf("  swapped : state %llu bytes, hash %016llx, trace %016llx\n", (unsigned long long)got.bytes,
           (unsigned long long)got.hash, (unsigned long long)got_trace);
    printf("  %s\n", same && totals.swaps ? "MATCH" : "MISMATCH");
    return same && totals.swaps ? 0 : 1;
}

/* ---- setup ------------------------------------------------------------------ */

static uint32_t AGES_CALL worker_count(void* user) { return ages_cli_pool_workers((const ages_cli_pool*)user); }

static uint32_t default_workers(void)
{
#if defined(_WIN32)
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    const long n = (long)info.dwNumberOfProcessors;
#else
    const long n = sysconf(_SC_NPROCESSORS_ONLN);
#endif
    return n < 1 ? 1u : n > 4 ? 4u : (uint32_t)n;
}

static int usage(void)
{
    fprintf(stderr,
            "usage: ages_host_cli list\n"
            "       ages_host_cli run <lib | scenario> [--frames N]\n"
            "       ages_host_cli swaptest <name> <libA> <libB> [--frames N] [--every K]\n"
            "options: --with name=path   --staging DIR   --workers N   --verbose\n");
    return 2;
}

static int parse_u32(const char* s, uint32_t* out)
{
    char* end = 0;
    const unsigned long v = s ? strtoul(s, &end, 10) : 0;
    if (!s || !*s || *end || v == 0 || v > 100000000ul) return 0;
    *out = (uint32_t)v;
    return 1;
}

int main(int argc, char** argv)
{
    static options opt;
    opt.frames = 1000;
    opt.every = 100;
    opt.workers = default_workers();
    snprintf(opt.exe_dir, sizeof opt.exe_dir, "%s", argv[0]);
    {
        char* slash = opt.exe_dir + strlen(opt.exe_dir);
        while (slash > opt.exe_dir && slash[-1] != '/' && slash[-1] != '\\') --slash;
        if (slash > opt.exe_dir) slash[-1] = 0;
        else snprintf(opt.exe_dir, sizeof opt.exe_dir, ".");
    }
    /* Right-handed, Z-up, X forward. */
    opt.space.size = sizeof opt.space;
    opt.space.version = AGES_SPACE_VERSION;
    opt.space.up.z = 1.0f;
    opt.space.forward.x = 1.0f;
    opt.space.right.y = -1.0f;
    opt.space.handedness = AGES_HANDED_RIGHT;
    opt.space.meters_per_unit = 1.0f;

    const char* args[8];
    int n = 0;
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        const char* value = i + 1 < argc ? argv[i + 1] : 0;
        if (strcmp(a, "--frames") == 0) {
            if (!parse_u32(value, &opt.frames)) return usage();
            ++i;
        } else if (strcmp(a, "--every") == 0) {
            if (!parse_u32(value, &opt.every)) return usage();
            ++i;
        } else if (strcmp(a, "--workers") == 0) {
            if (!parse_u32(value, &opt.workers) || opt.workers > AGES_CLI_MAX_WORKERS) return usage();
            ++i;
        } else if (strcmp(a, "--staging") == 0 && value) {
            opt.staging = value;
            ++i;
        } else if (strcmp(a, "--with") == 0 && value && opt.with_count < MAX_WITH) {
            char* eq = strchr(argv[i + 1], '=');
            if (!eq) return usage();
            *eq = 0;
            opt.with_name[opt.with_count] = argv[i + 1];
            opt.with_path[opt.with_count++] = eq + 1;
            ++i;
        } else if (strcmp(a, "--verbose") == 0) {
            opt.verbose = 1;
        } else if (a[0] == '-' || n == 8) {
            return usage();
        } else {
            args[n++] = a;
        }
    }
    if (n == 1 && strcmp(args[0], "list") == 0) {
        for (uint32_t i = 0; i < ages_cli_scenario_count(); ++i) printf("%s\n", ages_cli_scenario_file(i));
        return 0;
    }
    const int is_run = n == 2 && strcmp(args[0], "run") == 0;
    const int is_swap = n == 4 && strcmp(args[0], "swaptest") == 0;
    if (!is_run && !is_swap) return usage();

    char staging[PATH_CAP];
    int own_staging = 0;
    if (opt.staging) {
        snprintf(staging, sizeof staging, "%s", opt.staging);
    } else {
#if defined(_WIN32)
        char tmp[PATH_CAP - 64];
        const DWORD len = GetTempPathA(sizeof tmp, tmp);
        snprintf(staging, sizeof staging, "%sages-cli-%lu", len && len < sizeof tmp ? tmp : ".\\",
                 (unsigned long)GetCurrentProcessId());
#else
        const char* tmp = getenv("TMPDIR");
        snprintf(staging, sizeof staging, "%s/ages-cli-XXXXXX", tmp && *tmp ? tmp : "/tmp");
        if (!mkdtemp(staging)) {
            perror("mkdtemp");
            return 1;
        }
#endif
        own_staging = 1;
    }

    ages_host_api host;
    memset(&host, 0, sizeof host); /* null functions: the loader's defaults */
    host.size = sizeof host;
    host.version = AGES_HOST_API_VERSION;
    host.space = &opt.space;
    ages_cli_pool* pool = ages_cli_pool_create(opt.workers);
    if (!pool) {
        fprintf(stderr, "cannot start the parallel_for pool\n");
        return 1;
    }
    if (ages_cli_pool_workers(pool) > 1) {
        host.user = pool;
        host.parallel_for = ages_cli_parallel_for;
        host.worker_count = worker_count;
        host.flags = AGES_HOST_FLAG_FRAME_PARALLEL;
    }
    ages_loader_config config;
    memset(&config, 0, sizeof config);
    config.size = sizeof config;
    config.version = AGES_LOADER_CONFIG_VERSION;
    config.staging_dir = staging;
    config.host = &host;
    config.flags = AGES_LOADER_SHADOW_COPY;
    const ages_result res = ages_loader_init(&config);
    if (res < 0) {
        fprintf(stderr, "ages_loader_init failed (%d)\n", (int)res);
        return 1;
    }

    const int status = is_run ? cmd_run(&opt, args[1]) : cmd_swaptest(&opt, args[1], args[2], args[3]);
    ages_cli_pool_destroy(pool); /* after the libraries are closed */
    if (own_staging) {
#if defined(_WIN32)
        _rmdir(staging);
#else
        rmdir(staging); /* the loader removed its copies */
#endif
    }
    return status;
}
