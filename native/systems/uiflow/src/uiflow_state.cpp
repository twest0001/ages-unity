// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blob: chunks UFPL (clock, players, layers), UFSC (screens), UFBD
// (bindings), UFIN (input), UFEV (queued events). Catalogs are not saved; the
// host registers them before state_load. Every struct written whole has its
// padding as named fields.
#include "ages/core/blob.hpp"
#include "uiflow_internal.hpp"

namespace ages {
namespace uiflow {
namespace {

constexpr uint32_t kVersion = 1;
constexpr uint32_t kMaxTags = 1024;  // held keys, filters, locks

constexpr uint32_t kPlayers = AGES_FOURCC('U', 'F', 'P', 'L');
constexpr uint32_t kScreens = AGES_FOURCC('U', 'F', 'S', 'C');
constexpr uint32_t kBindings = AGES_FOURCC('U', 'F', 'B', 'D');
constexpr uint32_t kInput = AGES_FOURCC('U', 'F', 'I', 'N');
constexpr uint32_t kEvents = AGES_FOURCC('U', 'F', 'E', 'V');

static_assert(sizeof(Screen) == 96 && sizeof(Binding) == 96 && sizeof(InputTag) == 8,
              "written whole: no hidden padding");

struct PlayerRec {
    ages_uiflow_player_desc desc;
    uint64_t active_root, leaf;
    ages_uiflow_input_config config;
    uint32_t flags, bar_dirty;
    uint32_t layers, screens, bindings, held_keys;
};
static_assert(sizeof(PlayerRec) == 112, "no hidden padding");

struct LayerRec {
    ages_uiflow_layer_desc desc;
    uint64_t id, player, create_seq, root_screen, shown, incoming;
    float transition_left;
    uint32_t screens, releasing, _pad0;
};
static_assert(sizeof(LayerRec) == 96, "no hidden padding");

struct InputRec {
    double last_change, thrash_began;
    int32_t raw_type, current_type;
    uint32_t family_id, hardware_id;
    int32_t recent_changes, thrash_locked;
    uint32_t filters, locks;
};
static_assert(sizeof(InputRec) == 48, "no hidden padding");

template <class T>
bool put_array(BlobWriter& w, const Array<T>& a)
{
    return a.empty() || w.write(a.data(), uint64_t(a.size()) * sizeof(T));
}

// NaN fails every comparison, so this rejects it too.
bool finite(double v) { return v >= -1.0e300 && v <= 1.0e300; }
bool unit(float v) { return v >= 0.0f && v <= 1.0f; }
bool non_negative(float v) { return v >= 0.0f && v <= 3.402823466e38f; }
bool valid_type(int32_t t) { return t >= 0 && t < AGES_UIFLOW_INPUT_COUNT; }
bool valid_mode(int32_t m) { return m >= AGES_UIFLOW_MODE_MENU && m <= AGES_UIFLOW_MODE_ALL; }

// Back to a context that holds only its catalogs.
void wipe(Context& c)
{
    for (uint32_t i = 0; i < c.players.size(); ++i)
        if (c.players[i]) c.host.destroy(c.players[i]);
    for (uint32_t i = 0; i < c.layers.size(); ++i)
        if (c.layers[i]) c.host.destroy(c.layers[i]);
    c.players.clear();
    c.layers.clear();
    c.screens.clear();
    c.bindings.clear();
    c.player_ids.clear();
    c.layer_ids.clear();
    c.screen_ids.clear();
    c.binding_ids.clear();
    c.now = 0.0;
    c.seq = 0;
}

// Every id of `list` is live in `pool` and not listed by anyone before.
bool claim(const HandlePool& pool, const Array<uint64_t>& list, Array<uint8_t>& seen)
{
    for (uint32_t i = 0; i < list.size(); ++i) {
        if (!pool.valid(list[i])) return false;
        uint8_t& s = seen[HandlePool::index(list[i])];
        if (s) return false;
        s = 1;
    }
    return true;
}

bool list_has(const Array<uint64_t>& list, uint64_t id)
{
    for (uint32_t i = 0; i < list.size(); ++i)
        if (list[i] == id) return true;
    return false;
}

// Find the chunk `tag` and leave the read cursor at its payload.
ages_result seek(BlobReader& r, uint32_t tag)
{
    r.rewind();
    ages_state_chunk chunk;
    while (r.next_chunk(&chunk))
        if (chunk.tag == tag) return chunk.version == kVersion ? AGES_OK : AGES_ERR_CORRUPT_DATA;
    return AGES_ERR_CORRUPT_DATA;
}

#define TRY(expr)                                      \
    do {                                               \
        const ages_result try_result = (expr);         \
        if (try_result != AGES_OK) return try_result;  \
    } while (0)
#define CHECK_DATA(cond)                            \
    do {                                            \
        if (!(cond)) return AGES_ERR_CORRUPT_DATA;  \
    } while (0)

ages_result read_players(Context& c, BlobReader& r)
{
    TRY(seek(r, kPlayers));
    TRY(r.get(&c.now));
    TRY(r.get(&c.seq));
    CHECK_DATA(finite(c.now) && c.now >= 0.0);
    TRY(c.player_ids.load(r));
    TRY(c.layer_ids.load(r));
    CHECK_DATA(c.player_ids.slot_count() <= AGES_UIFLOW_MAX_PLAYERS &&
               c.layer_ids.slot_count() <= AGES_UIFLOW_MAX_PLAYERS * AGES_UIFLOW_MAX_LAYERS);
    if (!c.players.resize(c.player_ids.slot_count()) || !c.layers.resize(c.layer_ids.slot_count()))
        return AGES_ERR_OUT_OF_MEMORY;

    for (uint32_t i = 0; i < c.player_ids.size(); ++i) {
        PlayerRec rec;
        TRY(r.get(&rec));
        CHECK_DATA(rec.layers <= AGES_UIFLOW_MAX_LAYERS && rec.screens <= AGES_UIFLOW_MAX_SCREENS &&
                   rec.bindings <= AGES_UIFLOW_MAX_BINDINGS && rec.held_keys <= kMaxTags);
        CHECK_DATA(valid_mode(rec.config.mode) && valid_mode(rec.desc.default_config.mode));
        Player* p = c.host.create<Player>(c.host);
        if (!p) return AGES_ERR_OUT_OF_MEMORY;
        c.players[c.player_ids.index_at(i)] = p;
        p->id = c.player_ids.id_at(i);
        p->desc = rec.desc;
        p->active_root = rec.active_root;
        p->leaf = rec.leaf;
        p->config = rec.config;
        p->flags = rec.flags;
        p->bar_dirty = rec.bar_dirty != 0;
        TRY(r.read_array(&p->layers, rec.layers));
        TRY(r.read_array(&p->screens, rec.screens));
        TRY(r.read_array(&p->bindings, rec.bindings));
        TRY(r.read_array(&p->held_keys, rec.held_keys));
        if (p->desc.catalog_id && !catalog_exists(c, p->desc.catalog_id)) return AGES_ERR_NOT_FOUND;
    }

    for (uint32_t i = 0; i < c.layer_ids.size(); ++i) {
        LayerRec rec;
        TRY(r.get(&rec));
        CHECK_DATA(rec.screens <= AGES_UIFLOW_MAX_SCREENS && rec.releasing <= AGES_UIFLOW_MAX_SCREENS);
        CHECK_DATA(rec.id == c.layer_ids.id_at(i) && c.player_ids.valid(rec.player));
        CHECK_DATA(rec.desc.kind == AGES_UIFLOW_LAYER_STACK || rec.desc.kind == AGES_UIFLOW_LAYER_QUEUE);
        CHECK_DATA(non_negative(rec.transition_left) && non_negative(rec.desc.transition_duration));
        Layer* l = c.host.create<Layer>(c.host);
        if (!l) return AGES_ERR_OUT_OF_MEMORY;
        c.layers[c.layer_ids.index_at(i)] = l;
        l->desc = rec.desc;
        l->id = rec.id;
        l->player = rec.player;
        l->create_seq = rec.create_seq;
        l->root_screen = rec.root_screen;
        l->shown = rec.shown;
        l->incoming = rec.incoming;
        l->transition_left = rec.transition_left;
        TRY(r.read_array(&l->screens, rec.screens));
        TRY(r.read_array(&l->releasing, rec.releasing));
    }
    return AGES_OK;
}

ages_result read_objects(Context& c, BlobReader& r)
{
    TRY(seek(r, kScreens));
    TRY(c.screen_ids.load(r));
    CHECK_DATA(c.screen_ids.slot_count() <= AGES_UIFLOW_MAX_SCREENS);
    if (!c.screens.resize(c.screen_ids.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < c.screen_ids.size(); ++i) TRY(r.get(&c.screens[c.screen_ids.index_at(i)]));

    TRY(seek(r, kBindings));
    TRY(c.binding_ids.load(r));
    CHECK_DATA(c.binding_ids.slot_count() <= AGES_UIFLOW_MAX_BINDINGS);
    if (!c.bindings.resize(c.binding_ids.slot_count())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < c.binding_ids.size(); ++i) TRY(r.get(&c.bindings[c.binding_ids.index_at(i)]));

    TRY(seek(r, kInput));
    for (uint32_t i = 0; i < c.player_ids.size(); ++i) {
        InputState& s = c.players[c.player_ids.index_at(i)]->input;
        InputRec rec;
        TRY(r.get(&rec));
        CHECK_DATA(finite(rec.last_change) && finite(rec.thrash_began) && valid_type(rec.raw_type) &&
                   valid_type(rec.current_type) && rec.filters <= kMaxTags && rec.locks <= kMaxTags);
        s.last_change = rec.last_change;
        s.thrash_began = rec.thrash_began;
        s.raw_type = rec.raw_type;
        s.current_type = rec.current_type;
        s.family_id = rec.family_id;
        s.hardware_id = rec.hardware_id;
        s.recent_changes = rec.recent_changes;
        s.thrash_locked = rec.thrash_locked != 0;
        TRY(r.read_array(&s.filters, rec.filters));
        TRY(r.read_array(&s.locks, rec.locks));
        for (uint32_t k = 0; k < s.filters.size(); ++k) CHECK_DATA(valid_type(s.filters[k].input_type));
        for (uint32_t k = 0; k < s.locks.size(); ++k) CHECK_DATA(valid_type(s.locks[k].input_type));
    }

    TRY(seek(r, kEvents));
    for (uint32_t i = 0; i < c.player_ids.size(); ++i) {
        Player& p = *c.players[c.player_ids.index_at(i)];
        uint32_t count = 0;
        TRY(r.get(&count));
        CHECK_DATA(count <= AGES_UIFLOW_MAX_EVENTS);
        TRY(r.read_array(&p.events, count));
    }
    return AGES_OK;
}

// Cross references. Handles inside queued events may be stale by design.
ages_result validate(Context& c)
{
    Array<uint8_t> layers(c.host), screens(c.host), bindings(c.host);
    if (!layers.resize(c.layer_ids.slot_count()) || !screens.resize(c.screen_ids.slot_count()) ||
        !bindings.resize(c.binding_ids.slot_count()))
        return AGES_ERR_OUT_OF_MEMORY;
    uint32_t layer_total = 0, screen_total = 0, binding_total = 0;

    for (uint32_t i = 0; i < c.player_ids.size(); ++i) {
        const Player& p = *c.players[c.player_ids.index_at(i)];
        CHECK_DATA(claim(c.layer_ids, p.layers, layers) && claim(c.screen_ids, p.screens, screens) &&
                   claim(c.binding_ids, p.bindings, bindings));
        layer_total += p.layers.size();
        screen_total += p.screens.size();
        binding_total += p.bindings.size();
        CHECK_DATA(!p.active_root || list_has(p.screens, p.active_root));
        CHECK_DATA(!p.leaf || list_has(p.screens, p.leaf));

        for (uint32_t k = 0; k < p.screens.size(); ++k) {
            const Screen& s = *c.screen(p.screens[k]);
            CHECK_DATA(s.player == p.id && s.active <= 1u && !(s.layer && s.parent));
            CHECK_DATA(!s.layer || list_has(p.layers, s.layer));
            // As at creation: the config of a screen without the flag is not read.
            CHECK_DATA(!(s.desc.flags & AGES_UIFLOW_SCREEN_HAS_INPUT_CONFIG) || valid_mode(s.desc.config.mode));
            // Bounded walk: a cycle or too deep a chain is corrupt.
            uint64_t up = s.parent;
            for (uint32_t depth = 0; up; ++depth) {
                CHECK_DATA(depth < AGES_UIFLOW_MAX_DEPTH && list_has(p.screens, up));
                up = c.screen(up)->parent;
            }
        }
        for (uint32_t k = 0; k < p.layers.size(); ++k) {
            const Layer& l = *c.layer(p.layers[k]);
            CHECK_DATA(l.player == p.id);
            for (uint32_t j = 0; j < l.screens.size(); ++j)
                CHECK_DATA(list_has(p.screens, l.screens[j]) && c.screen(l.screens[j])->layer == l.id);
            for (uint32_t j = 0; j < l.releasing.size(); ++j)
                CHECK_DATA(list_has(p.screens, l.releasing[j]) && c.screen(l.releasing[j])->layer == l.id);
            CHECK_DATA(!l.shown || list_has(p.screens, l.shown));
            CHECK_DATA(!l.root_screen || (!l.screens.empty() && l.screens[0] == l.root_screen));
        }
        for (uint32_t k = 0; k < p.bindings.size(); ++k) {
            const Binding& b = *c.binding(p.bindings[k]);
            CHECK_DATA(b.player == p.id && b.desc.action_id && valid_mode(b.desc.input_mode));
            CHECK_DATA(b.desc.screen.id ? list_has(p.screens, b.desc.screen.id)
                                        : (b.desc.flags & AGES_UIFLOW_BIND_PERSISTENT) != 0);
            CHECK_DATA(finite(b.hold_start) && unit(b.hold_resume) && unit(b.hold_progress) &&
                       non_negative(b.hold_time) && non_negative(b.rollback_time));
        }
    }
    CHECK_DATA(layer_total == c.layer_ids.size() && screen_total == c.screen_ids.size() &&
               binding_total == c.binding_ids.size());
    return AGES_OK;
}

ages_result load_all(Context& c, const void* blob, uint64_t blob_size)
{
    BlobReader r;
    TRY(r.open(blob, blob_size, "uiflow"));
    CHECK_DATA(r.schema() == AGES_UIFLOW_STATE_SCHEMA);
    TRY(read_players(c, r));
    TRY(read_objects(c, r));
    return validate(c);
}

#undef TRY
#undef CHECK_DATA

}  // namespace

ages_result state_save(Context& c, const ages_writer* out)
{
    BlobWriter w(c.host, "uiflow", AGES_UIFLOW_STATE_SCHEMA);

    w.begin_chunk(kPlayers, kVersion, AGES_CHUNK_REQUIRED);
    w.put(c.now);
    w.put(c.seq);
    c.player_ids.save(w);
    c.layer_ids.save(w);
    for (uint32_t i = 0; i < c.player_ids.size(); ++i) {
        const Player& p = *c.players[c.player_ids.index_at(i)];
        const PlayerRec rec = { p.desc,          p.active_root,    p.leaf,           p.config,
                                p.flags,         p.bar_dirty,      p.layers.size(),  p.screens.size(),
                                p.bindings.size(), p.held_keys.size() };
        w.put(rec);
        put_array(w, p.layers);
        put_array(w, p.screens);
        put_array(w, p.bindings);
        put_array(w, p.held_keys);
    }
    for (uint32_t i = 0; i < c.layer_ids.size(); ++i) {
        const Layer& l = *c.layers[c.layer_ids.index_at(i)];
        const LayerRec rec = { l.desc,  l.id,       l.player,          l.create_seq,     l.root_screen,
                               l.shown, l.incoming, l.transition_left, l.screens.size(), l.releasing.size(),
                               0u };
        w.put(rec);
        put_array(w, l.screens);
        put_array(w, l.releasing);
    }
    w.end_chunk();

    w.begin_chunk(kScreens, kVersion, AGES_CHUNK_REQUIRED);
    c.screen_ids.save(w);
    for (uint32_t i = 0; i < c.screen_ids.size(); ++i) w.put(c.screens[c.screen_ids.index_at(i)]);
    w.end_chunk();

    w.begin_chunk(kBindings, kVersion, AGES_CHUNK_REQUIRED);
    c.binding_ids.save(w);
    for (uint32_t i = 0; i < c.binding_ids.size(); ++i) w.put(c.bindings[c.binding_ids.index_at(i)]);
    w.end_chunk();

    w.begin_chunk(kInput, kVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0; i < c.player_ids.size(); ++i) {
        const InputState& s = c.players[c.player_ids.index_at(i)]->input;
        const InputRec rec = { s.last_change,    s.thrash_began,   s.raw_type,        s.current_type,
                               s.family_id,      s.hardware_id,    s.recent_changes,  s.thrash_locked,
                               s.filters.size(), s.locks.size() };
        w.put(rec);
        put_array(w, s.filters);
        put_array(w, s.locks);
    }
    w.end_chunk();

    w.begin_chunk(kEvents, kVersion, AGES_CHUNK_REQUIRED);
    for (uint32_t i = 0; i < c.player_ids.size(); ++i) {
        const Player& p = *c.players[c.player_ids.index_at(i)];
        w.put(uint32_t(p.events.size()));
        put_array(w, p.events);
    }
    w.end_chunk();

    return w.finish(out);
}

ages_result state_load(Context& c, const void* blob, uint64_t blob_size)
{
    wipe(c);
    const ages_result r = load_all(c, blob, blob_size);
    if (r != AGES_OK) wipe(c);
    return r;
}

}  // namespace uiflow
}  // namespace ages
