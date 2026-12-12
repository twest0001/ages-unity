// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// test_plugin.cpp - descriptor, query, function table, handle checks (AGES own code).
#include "replay_session.hpp"

using namespace rt;

static void bad_handles(Lib& lib, ages_replay_recorder h) {
    const ages_replay_api* a = lib.api;
    ages_plugin_ctx* c = lib.ctx;
    const ages_result bad = AGES_ERR_INVALID_HANDLE;
    uint32_t n = 0;
    ages_replay_class_desc cd = {};
    ages_replay_spawn sp = {};
    ages_replay_channel_write w = {};
    ages_replay_event ev = {};
    ages_replay_marker_desc m = {};
    ages_replay_recorder_stats st = {};
    ages_writer wr = {};
    uint64_t key = 1;
    T_CHECK(a->destroy_recorder(c, h) == bad);
    T_CHECK(a->register_class(c, h, &cd, &n) == bad);
    T_CHECK(a->begin_frame(c, h, 0, 0) == bad);
    T_CHECK(a->spawn(c, h, &sp, 1, &n) == bad);
    T_CHECK(a->despawn(c, h, &key, 1) == bad);
    T_CHECK(a->write_channel(c, h, &w) == bad);
    T_CHECK(a->add_events(c, h, &ev, 1) == bad);
    T_CHECK(a->end_frame(c, h, 0, &n) == bad);
    T_CHECK(a->encode_range(c, h, 0, 0, 0) == bad);
    T_CHECK(a->commit_frame(c, h) == bad);
    T_CHECK(a->request_keyframe(c, h, 0) == bad);
    T_CHECK(a->begin_segment(c, h, "s") == bad);
    T_CHECK(a->set_marker(c, h, &m) == bad);
    T_CHECK(a->drain_ops(c, h, nullptr, 0, &n) == bad);
    T_CHECK(a->finalize(c, h) == bad);
    T_CHECK(a->snapshot(c, h, 0, 1, &wr) == bad);
    T_CHECK(a->get_recorder_stats(c, h, &st) == bad);
}

static void stubbed_players(Lib& lib) {
    const ages_replay_api* a = lib.api;
    ages_plugin_ctx* c = lib.ctx;
    const ages_result no = AGES_ERR_UNSUPPORTED;
    if (a->create_player(c, nullptr, nullptr) != no) return; // the real player is linked
    const ages_replay_player p = { 1 };
    T_CHECK(a->destroy_player(c, p) == no);
    T_CHECK(a->set_source_memory(c, p, nullptr, 0, 0) == no);
    T_CHECK(a->get_requests(c, p, nullptr, 0, nullptr) == no);
    T_CHECK(a->provide(c, p, 0, nullptr, 0) == no);
    T_CHECK(a->get_info(c, p, nullptr) == no);
    T_CHECK(a->get_class(c, p, 0, nullptr, nullptr, 0) == no);
    T_CHECK(a->get_text(c, p, 0, 0, nullptr, 0, nullptr) == no);
    T_CHECK(a->get_keyframe_times(c, p, nullptr, 0, nullptr) == no);
    T_CHECK(a->get_markers(c, p, nullptr, nullptr, 0, nullptr) == no);
    T_CHECK(a->read_marker_data(c, p, 0, nullptr, 0, nullptr) == no);
    T_CHECK(a->advance(c, p, 0) == no);
    T_CHECK(a->seek(c, p, 0) == no);
    T_CHECK(a->jump_to_live(c, p) == no);
    T_CHECK(a->get_state(c, p, nullptr) == no);
    T_CHECK(a->get_changes(c, p, nullptr, 0, nullptr) == no);
    T_CHECK(a->get_events(c, p, nullptr, 0, nullptr) == no);
    ages_view v = {};
    T_CHECK(a->sample_channel(c, p, 0, 0, nullptr, 0, &v) == no);
    T_CHECK(a->read_value(c, p, 0, 0, nullptr, 0, nullptr) == no);
    T_CHECK(a->find_slot(c, p, 0, nullptr) == no);
}

int main() {
    T_CHECK(ages_plugin_get(999) == nullptr);
    const ages_plugin_desc* d = ages_plugin_get(AGES_ABI_MAJOR);
    T_CHECK(d != nullptr);
    T_CHECK(d->size == sizeof *d && d->version == AGES_PLUGIN_DESC_VERSION);
    T_CHECK(d->abi_major == AGES_ABI_MAJOR && d->abi_minor == AGES_ABI_MINOR);
    T_CHECK(strcmp(d->name, "replay") == 0 && d->build_id);
    T_CHECK(d->api_major == 1 && d->api_minor == 0 && d->state_schema == 1 && d->state_schema_min == 1);
    T_CHECK(d->capabilities == (AGES_CAP_STATE_SAVE | AGES_CAP_BATCH_JOBS | AGES_CAP_DETERMINISTIC));

    ages_plugin_ctx* none = nullptr;
    T_CHECK(d->init(nullptr, &none) == AGES_ERR_INVALID_ARG && !none);
    Lib lib;
    lib.open();
    const ages_replay_api* a = lib.api;
    T_CHECK(a->size == sizeof(ages_replay_api) && a->version == AGES_REPLAY_API_MINOR);
    void* const* entries = reinterpret_cast<void* const*>(reinterpret_cast<const char*>(a) + 8);
    for (uint32_t i = 0; i < 40; ++i) T_CHECK(entries[i] != nullptr);

    const struct { const char* key; int64_t value; } keys[] = {
        { "max_recorders", 16 }, { "max_players", 64 }, { "format_version", 1 }, { "codec_version", 1 },
        { "max_channels", 32 }, { "max_var_bytes", 65536 }, { "keyframe_slices", 0 } };
    for (const auto& k : keys) {
        int64_t v = -1;
        T_CHECK_OK(d->query(lib.ctx, k.key, &v));
        T_CHECK(v == k.value);
    }
    int64_t v = 0;
    T_CHECK(d->query(lib.ctx, "max_nothing", &v) == AGES_ERR_NOT_FOUND);

    stubbed_players(lib);

    bad_handles(lib, { 0 });
    bad_handles(lib, { 0xFFFFFFFFFFFFFFFFull });
    {
        Config c;
        Session s(lib, c);
        s.create();
        T_CHECK_OK(a->destroy_recorder(lib.ctx, s.rec));
        bad_handles(lib, s.rec); // stale
        // At most 16 recorders.
        Vec<ages_replay_recorder> all;
        ages_replay_recorder_desc rd = {};
        rd.size = sizeof rd;
        rd.version = 1;
        rd.storage = AGES_REPLAY_STORAGE_FILE_OPS;
        for (uint32_t i = 0; i < AGES_REPLAY_MAX_RECORDERS; ++i) {
            ages_replay_recorder r = {};
            T_CHECK_OK(a->create_recorder(lib.ctx, &rd, &r));
            all.push(r);
        }
        ages_replay_recorder r = {};
        T_CHECK(a->create_recorder(lib.ctx, &rd, &r) == AGES_ERR_STATE && !r.id);
        // Bad descriptions.
        T_CHECK_OK(a->destroy_recorder(lib.ctx, all[0]));
        rd.storage = 3;
        T_CHECK(a->create_recorder(lib.ctx, &rd, &r) == AGES_ERR_INVALID_ARG);
        rd.storage = AGES_REPLAY_STORAGE_MEMORY_RING; // ring_seconds below a keyframe interval
        T_CHECK(a->create_recorder(lib.ctx, &rd, &r) == AGES_ERR_INVALID_ARG);
        rd.storage = AGES_REPLAY_STORAGE_FILE_OPS;
        rd.keyframe_interval_s = 0.1;
        T_CHECK(a->create_recorder(lib.ctx, &rd, &r) == AGES_ERR_INVALID_ARG);
        // The rest are destroyed by shutdown.
    }
    lib.close();
    T_CHECK(test_host_live_bytes() == 0);
    return t_finish("replay_plugin");
}
