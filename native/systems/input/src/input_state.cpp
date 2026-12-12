// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// State blobs (DESIGN section 7) and the remap blob for save games. Everything is
// written field by field; loading treats the bytes as untrusted. Assets are not
// state: the host registers them before a load.

#include <string.h>

#include "ages/core/blob.hpp"
#include "epic/internal/ages/epic/ages_input_epic.h"

namespace ages {
namespace input {

void init_player(Player& p, const Host& host)
{
    p.host = host;
    p.contexts.init(host);
    p.mode_tags.init(host);
    p.mode_expanded.init(host);
    p.keys.init(host);
    p.mappings.init(host);
    p.mods.init(host);
    p.trigs.init(host);
    p.actions.init(host);
    p.action_mods.init(host);
    p.action_trigs.init(host);
    p.ignored.init(host);
    p.injected.init(host);
    p.continuous.init(host);
    p.remaps.init(host);
    p.params.size = sizeof(p.params);
    p.params.version = AGES_INPUT_PLAYER_PARAMS_VERSION;
    p.params.fov = 1.3962634f;  // 80 degrees
    p.params.time_dilation = 1.f;
}

namespace {

constexpr uint32_t kPool = AGES_FOURCC('I', 'N', 'P', 'G');
constexpr uint32_t kPlayer = AGES_FOURCC('I', 'N', 'P', 'P');
constexpr uint32_t kRemaps = AGES_FOURCC('I', 'N', 'P', 'R');
constexpr uint32_t kActions = AGES_FOURCC('I', 'N', 'P', 'A');
constexpr uint32_t kMappings = AGES_FOURCC('I', 'N', 'P', 'M');
constexpr uint32_t kChunkVersion = 1;
constexpr uint32_t kMaxContinuous = 1024;
constexpr uint32_t kMaxIgnored = AGES_INPUT_MAX_MAPPINGS_PER_PLAYER * 4;
constexpr uint32_t kClassMask = AGES_INPUT_KEY_GAMEPAD | AGES_INPUT_KEY_TOUCH | AGES_INPUT_KEY_GESTURE;

// Reads with a sticky failure flag.
struct In {
    BlobReader& r;
    bool ok = true;

    template <class T>
    T get()
    {
        T v{};
        if (ok && r.get(&v) != AGES_OK) ok = false;
        return v;
    }
    float finite()
    {
        const float v = get<float>();
        if (!__builtin_isfinite(v)) ok = false;
        return v;
    }
    // A count that its items could still fit in the chunk.
    uint32_t count(uint32_t limit, uint32_t item_size)
    {
        const uint32_t n = get<uint32_t>();
        if (n > limit || uint64_t(n) * item_size > r.remaining()) ok = false;
        return ok ? n : 0;
    }
};

void put_trigger(BlobWriter& w, const TrigInst& t)
{
    w.put(t.def.type);
    for (float f : t.state.last_value) w.put(f);
    w.put(t.state.last_type);
    w.put(t.state.held);
    w.put(t.state.flags);
    w.put(t.state.count);
    w.put(t.state.repeat_time);
}
constexpr uint32_t kTriggerBytes = 40;

struct SavedTrigger {
    int32_t type;
    TrigState state;
};

SavedTrigger get_trigger(In& in)
{
    SavedTrigger t{};
    t.type = in.get<int32_t>();
    for (float& f : t.state.last_value) f = in.get<float>();
    t.state.last_type = in.get<int32_t>();
    t.state.held = in.get<float>();
    t.state.flags = in.get<uint32_t>();
    t.state.count = in.get<int32_t>();
    t.state.repeat_time = in.get<double>();
    // Evaluation increments the count: keep it far from overflow.
    if (t.state.last_type < AGES_INPUT_VALUE_BOOL || t.state.last_type > AGES_INPUT_VALUE_AXIS3 ||
        t.state.count < 0 || t.state.count > (1 << 30))
        in.ok = false;
    return t;
}

void put_modifier(BlobWriter& w, const ModInst& m)
{
    w.put(m.def.type);
    for (float f : m.state.a) w.put(f);
    for (float f : m.state.b) w.put(f);
    w.put(m.state.zero_time);
    w.put(m.state.total_time);
    w.put(m.state.samples);
    w.put(m.state.a_type);
}
constexpr uint32_t kModifierBytes = 44;

struct SavedModifier {
    int32_t type;
    ModState state;
};

SavedModifier get_modifier(In& in)
{
    SavedModifier m{};
    m.type = in.get<int32_t>();
    for (float& f : m.state.a) f = in.get<float>();
    for (float& f : m.state.b) f = in.get<float>();
    m.state.zero_time = in.get<float>();
    m.state.total_time = in.get<float>();
    m.state.samples = in.get<uint32_t>();
    m.state.a_type = in.get<int32_t>();
    if (m.state.a_type < AGES_INPUT_VALUE_BOOL || m.state.a_type > AGES_INPUT_VALUE_AXIS3) in.ok = false;
    return m;
}

void put_remaps(BlobWriter& w, const Player& p)
{
    w.put(p.profile_id);
    w.put(p.remaps.size());
    for (const ages_input_remap& r : p.remaps) w.put(r);  // five 32-bit fields, no padding
}

bool ordered(const ages_input_remap& a, const ages_input_remap& b)
{
    if (a.profile_id != b.profile_id) return a.profile_id < b.profile_id;
    if (a.name_id != b.name_id) return a.name_id < b.name_id;
    if (a.device_class != b.device_class) return a.device_class < b.device_class;
    return a.slot < b.slot;
}

ages_result get_remaps(In& in, uint32_t* profile, Array<ages_input_remap>& out)
{
    *profile = in.get<uint32_t>();
    const uint32_t n = in.count(AGES_INPUT_MAX_REMAPS, sizeof(ages_input_remap));
    out.clear();
    for (uint32_t i = 0; i < n && in.ok; ++i) {
        const ages_input_remap r = in.get<ages_input_remap>();
        if (r.name_id == AGES_INPUT_NONE || r.slot < 0 || r.slot > 63 || (r.device_class & ~kClassMask) ||
            (i && !ordered(out[i - 1], r)))
            in.ok = false;
        else if (!out.push(r))
            return AGES_ERR_OUT_OF_MEMORY;
    }
    return in.ok ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

void save_player(BlobWriter& w, const Player& p)
{
    w.begin_chunk(kPlayer, kChunkVersion, AGES_CHUNK_REQUIRED);
    w.put(p.id);
    w.put(p.params.fov);
    w.put(p.params.time_dilation);
    w.put(p.params.flags);
    w.put(p.profile_id);
    w.put(p.any_key);
    w.put(p.time);
    w.put(uint32_t(p.rebuild_pending));
    w.put(uint32_t(p.flush_actions_pending));
    w.put(uint32_t(p.ignore_held_pending));
    w.put(p.contexts.size());
    for (const AppliedContext& c : p.contexts) {
        w.put(c.context_id);
        w.put(c.priority);
        w.put(c.registrations);
    }
    w.put(p.mode_tags.size());
    for (uint32_t t : p.mode_tags) w.put(t);
    w.put(p.mode_expanded.size());
    for (uint32_t t : p.mode_expanded) w.put(t);
    w.put(p.keys.size());
    for (const KeyState& k : p.keys) {
        w.put(k.key_id);
        for (float f : k.raw) w.put(f);
        for (float f : k.pressed_value) w.put(f);
        w.put(k.down);
        w.put(k.down_previous);
        w.put(k.pressed);
        w.put(k.released);
    }
    w.put(p.ignored.size());
    for (const IgnoredKey& i : p.ignored) {
        w.put(i.key_id);
        w.put(i.action_id);
    }
    w.put(p.continuous.size());
    for (const ages_input_injection& i : p.continuous) w.put(i);
    w.end_chunk();

    w.begin_chunk(kRemaps, kChunkVersion, AGES_CHUNK_REQUIRED);
    w.put(p.id);
    put_remaps(w, p);
    w.end_chunk();

    w.begin_chunk(kActions, kChunkVersion, AGES_CHUNK_REQUIRED);
    w.put(p.id);
    w.put(p.actions.size());
    for (const ActionInst& a : p.actions) {
        w.put(a.action_id);
        for (float f : a.value.v) w.put(f);
        w.put(a.value.type);
        w.put(a.tracker);  // eight bytes
        w.put(a.last_state);
        w.put(a.internal_event);
        w.put(a.events);
        w.put(a.elapsed);
        w.put(a.triggered);
        w.put(uint32_t(a.remove_after_update));
        w.put(uint32_t(a.injected_last_update));
        w.put(a.mod_count);
        w.put(a.trig_count);
        for (uint32_t i = 0; i < a.mod_count; ++i) put_modifier(w, p.action_mods[a.mod_first + i]);
        for (uint32_t i = 0; i < a.trig_count; ++i) put_trigger(w, p.action_trigs[a.trig_first + i]);
    }
    w.end_chunk();

    w.begin_chunk(kMappings, kChunkVersion, AGES_CHUNK_REQUIRED);
    w.put(p.id);
    w.put(p.mappings.size());
    for (const Mapping& m : p.mappings) {
        w.put(m.action_id);
        w.put(m.key_id);
        w.put(m.mod_count);
        w.put(m.trig_count);
        for (uint32_t i = 0; i < m.mod_count; ++i) put_modifier(w, p.mods[m.mod_first + i]);
        for (uint32_t i = 0; i < m.trig_count; ++i) put_trigger(w, p.trigs[m.trig_first + i]);
    }
    w.end_chunk();
}

// What a rebuild would overwrite, kept until every player has been rebuilt.
struct Pending {
    Player* player;
    uint32_t any_key;
    uint32_t rebuild, flush, ignore_held;
    uint32_t ignored_first, ignored_count;
};

ages_result load_player(In& in, State& s, Player& p, Pending& pending, Array<IgnoredKey>& ignored)
{
    p.params.fov = in.finite();
    p.params.time_dilation = in.finite();
    p.params.flags = in.get<uint32_t>();
    p.profile_id = in.get<uint32_t>();
    pending.any_key = in.get<uint32_t>();
    p.time = in.get<double>();
    // The same ranges player_set_params accepts.
    if (!(p.params.fov > 0.f && p.params.fov < 3.14159265f) || p.params.time_dilation < 0.f ||
        (p.params.flags & ~AGES_INPUT_PLAYER_PAUSED) || !__builtin_isfinite(p.time) || p.time < 0.0)
        in.ok = false;
    pending.rebuild = in.get<uint32_t>();
    pending.flush = in.get<uint32_t>();
    pending.ignore_held = in.get<uint32_t>();

    uint32_t n = in.count(AGES_INPUT_MAX_CONTEXTS_PER_PLAYER, 12);
    for (uint32_t i = 0; i < n; ++i) {
        AppliedContext c{};
        c.context_id = in.get<uint32_t>();
        c.priority = in.get<int32_t>();
        c.registrations = in.get<uint32_t>();
        if (!find_context(s, c.context_id)) {
            s.host.logf(AGES_LOG_WARN, "input", "state: context %u is not registered, dropped", c.context_id);
            continue;
        }
        for (const AppliedContext& other : p.contexts)
            if (other.context_id == c.context_id) in.ok = false;  // applied once, counted
        if (!p.contexts.push(c)) return AGES_ERR_OUT_OF_MEMORY;
    }
    n = in.count(AGES_INPUT_MAX_MODE_TAGS, 4);
    for (uint32_t i = 0; i < n; ++i)
        if (!p.mode_tags.push(in.get<uint32_t>())) return AGES_ERR_OUT_OF_MEMORY;
    n = in.count(AGES_INPUT_MAX_MODE_TAGS, 4);
    for (uint32_t i = 0; i < n; ++i)
        if (!p.mode_expanded.push(in.get<uint32_t>())) return AGES_ERR_OUT_OF_MEMORY;
    n = in.count(AGES_INPUT_MAX_KEYS, 32);
    for (uint32_t i = 0; i < n && in.ok; ++i) {
        KeyState k{};
        k.key_id = in.get<uint32_t>();
        for (float& f : k.raw) f = in.finite();
        for (float& f : k.pressed_value) f = in.finite();
        k.down = in.get<uint8_t>();
        k.down_previous = in.get<uint8_t>();
        k.pressed = in.get<uint8_t>();
        k.released = in.get<uint8_t>();
        if (i && p.keys[i - 1].key_id >= k.key_id) in.ok = false;
        else if (!p.keys.push(k)) return AGES_ERR_OUT_OF_MEMORY;
    }
    n = in.count(kMaxIgnored, 8);
    pending.ignored_first = ignored.size();
    pending.ignored_count = n;
    for (uint32_t i = 0; i < n; ++i) {
        IgnoredKey k{};
        k.key_id = in.get<uint32_t>();
        k.action_id = in.get<uint32_t>();
        if (!ignored.push(k)) return AGES_ERR_OUT_OF_MEMORY;
    }
    n = in.count(kMaxContinuous, sizeof(ages_input_injection));
    for (uint32_t i = 0; i < n; ++i) {
        const ages_input_injection c = in.get<ages_input_injection>();
        for (float v : c.value)
            if (!__builtin_isfinite(v)) in.ok = false;
        if (!p.continuous.push(c)) return AGES_ERR_OUT_OF_MEMORY;
    }
    return in.ok ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

ages_result load_actions(In& in, State& s, Player& p)
{
    const uint32_t n = in.count(AGES_INPUT_MAX_ACTIONS, 40);
    for (uint32_t i = 0; i < n && in.ok; ++i) {
        const uint32_t action_id = in.get<uint32_t>();
        Value value{};
        for (float& f : value.v) f = in.get<float>();
        value.type = in.get<int32_t>();
        const Tracker tracker = in.get<Tracker>();
        const uint32_t last_state = in.get<uint32_t>();
        const uint32_t internal_event = in.get<uint32_t>();
        const uint32_t events = in.get<uint32_t>();
        const float elapsed = in.get<float>();
        const float triggered = in.get<float>();
        const uint32_t remove = in.get<uint32_t>();
        const uint32_t injected = in.get<uint32_t>();
        const uint32_t mod_count = in.count(AGES_INPUT_MAX_MODIFIERS, kModifierBytes);
        const uint32_t trig_count = in.count(AGES_INPUT_MAX_TRIGGERS, kTriggerBytes);
        if (value.type < AGES_INPUT_VALUE_BOOL || value.type > AGES_INPUT_VALUE_AXIS3 ||
            last_state > AGES_INPUT_STATE_TRIGGERED || internal_event > kEventTriggered ||
            tracker.no_trigger_state > AGES_INPUT_STATE_TRIGGERED)
            in.ok = false;

        // An action that no longer exists: read past it.
        const uint32_t at = in.ok ? ensure_action(s, p, action_id) : kNoAction;
        ActionInst* a = at == kNoAction ? nullptr : &p.actions[at];
        if (a) {
            a->value = value;
            a->tracker = tracker;
            a->last_state = last_state;
            a->internal_event = internal_event;
            a->events = events;
            a->elapsed = elapsed;
            a->triggered = triggered;
            a->remove_after_update = remove != 0;
            a->injected_last_update = injected != 0;
        }
        for (uint32_t m = 0; m < mod_count; ++m) {
            const SavedModifier saved = get_modifier(in);
            if (in.ok && a && a->mod_count == mod_count && p.action_mods[a->mod_first + m].def.type == saved.type)
                p.action_mods[a->mod_first + m].state = saved.state;
        }
        for (uint32_t t = 0; t < trig_count; ++t) {
            const SavedTrigger saved = get_trigger(in);
            if (in.ok && a && a->trig_count == trig_count && p.action_trigs[a->trig_first + t].def.type == saved.type)
                p.action_trigs[a->trig_first + t].state = saved.state;
        }
    }
    return in.ok ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

// `ignore_new`: the saved mappings predate a pending rebuild, so a mapping with no
// saved state is a new one and ignores a key already held, as the rebuild would have.
ages_result load_mappings(In& in, const State& s, Player& p, bool ignore_new)
{
    Array<uint8_t> used(s.host, AGES_MEM_TEMP);
    if (!used.resize(p.mappings.size())) return AGES_ERR_OUT_OF_MEMORY;
    const uint32_t n = in.count(AGES_INPUT_MAX_MAPPINGS_PER_PLAYER, 16);
    for (uint32_t i = 0; i < n && in.ok; ++i) {
        const uint32_t action_id = in.get<uint32_t>();
        const uint32_t key_id = in.get<uint32_t>();
        // Chains in a resolved mapping may carry library-added blockers.
        const uint32_t mod_count = in.count(AGES_INPUT_MAX_MODIFIERS, kModifierBytes);
        const uint32_t trig_count = in.count(AGES_INPUT_MAX_MAPPINGS_PER_PLAYER, kTriggerBytes);
        SavedModifier mods[AGES_INPUT_MAX_MODIFIERS] = {};
        for (uint32_t m = 0; m < mod_count; ++m) mods[m] = get_modifier(in);
        Array<SavedTrigger> trigs(s.host, AGES_MEM_TEMP);
        for (uint32_t t = 0; t < trig_count; ++t)
            if (!trigs.push(get_trigger(in))) return AGES_ERR_OUT_OF_MEMORY;
        if (!in.ok) break;

        // Same action, key and chain types: the rule a rebuild carries state by.
        for (uint32_t j = 0; j < p.mappings.size(); ++j) {
            const Mapping& m = p.mappings[j];
            if (used[j] || m.action_id != action_id || m.key_id != key_id || m.mod_count != mod_count ||
                m.trig_count != trig_count)
                continue;
            bool same = true;
            for (uint32_t k = 0; k < mod_count; ++k) same = same && p.mods[m.mod_first + k].def.type == mods[k].type;
            for (uint32_t k = 0; k < trig_count; ++k)
                same = same && p.trigs[m.trig_first + k].def.type == trigs[k].type;
            if (!same) continue;
            for (uint32_t k = 0; k < mod_count; ++k) p.mods[m.mod_first + k].state = mods[k].state;
            for (uint32_t k = 0; k < trig_count; ++k) p.trigs[m.trig_first + k].state = trigs[k].state;
            used[j] = 1;
            break;
        }
    }
    for (uint32_t j = 0; ignore_new && in.ok && j < p.mappings.size(); ++j) {
        if (used[j]) continue;
        const Mapping& m = p.mappings[j];
        const ActionAsset* action = find_action(s, m.action_id);
        if (!action || action->header->value_type != AGES_INPUT_VALUE_BOOL) continue;
        const ages_input_key_desc* d = find_key(s, m.key_id);
        const uint32_t read = d && d->virtual_of ? d->virtual_of : m.key_id;
        for (const KeyState& k : p.keys)
            if (k.key_id == read && k.down && !p.ignored.push(IgnoredKey{m.key_id, m.action_id}))
                return AGES_ERR_OUT_OF_MEMORY;
    }
    return in.ok ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

void destroy_players(State& s)
{
    for (uint32_t i = 0; i < s.players.size(); ++i) {
        if (s.players[i]) s.host.destroy(s.players[i]);
        s.players[i] = nullptr;
    }
    s.pool.clear();
    s.events.clear();
}

Player* player_of(State& s, uint64_t id)
{
    return s.pool.valid(id) ? s.players[HandlePool::index(id)] : nullptr;
}

ages_result load_chunks(State& s, BlobReader& r)
{
    Array<Pending> pending(s.host, AGES_MEM_TEMP);
    Array<IgnoredKey> ignored(s.host, AGES_MEM_TEMP);
    ages_state_chunk chunk;
    bool have_pool = false;

    // Pass 1: players, their contexts, keys and overrides.
    while (r.next_chunk(&chunk)) {
        const bool known = chunk.tag == kPool || chunk.tag == kPlayer || chunk.tag == kRemaps ||
                           chunk.tag == kActions || chunk.tag == kMappings;
        if (!known) {
            if (chunk.flags & AGES_CHUNK_REQUIRED) return AGES_ERR_CORRUPT_DATA;
            continue;
        }
        if (chunk.version != kChunkVersion) return AGES_ERR_CORRUPT_DATA;
        In in{r, true};
        if (chunk.tag == kPool) {
            if (have_pool) return AGES_ERR_CORRUPT_DATA;
            const ages_result res = s.pool.load(r);
            if (res != AGES_OK) return res;
            if (s.pool.slot_count() > AGES_INPUT_MAX_PLAYERS || !s.players.resize(s.pool.slot_count()))
                return AGES_ERR_CORRUPT_DATA;
            have_pool = true;
        } else if (chunk.tag == kPlayer) {
            const uint64_t id = in.get<uint64_t>();
            if (!have_pool || !s.pool.valid(id) || s.players[HandlePool::index(id)]) return AGES_ERR_CORRUPT_DATA;
            Player* p = s.host.create<Player>();
            if (!p) return AGES_ERR_OUT_OF_MEMORY;
            init_player(*p, s.host);
            p->id = id;
            s.players[HandlePool::index(id)] = p;
            Pending next{};
            next.player = p;
            const ages_result res = load_player(in, s, *p, next, ignored);
            if (res != AGES_OK) return res;
            if (!pending.push(next)) return AGES_ERR_OUT_OF_MEMORY;
        } else if (chunk.tag == kRemaps) {
            Player* p = player_of(s, in.get<uint64_t>());
            if (!p) return AGES_ERR_CORRUPT_DATA;
            const ages_result res = get_remaps(in, &p->profile_id, p->remaps);
            if (res != AGES_OK) return res;
        }
    }
    if (!have_pool || pending.size() != s.pool.size()) return AGES_ERR_CORRUPT_DATA;

    // Rebuild without ignoring held keys: they were already held.
    for (const Pending& w : pending) {
        w.player->ignore_held_pending = false;
        const ages_result res = rebuild(s, *w.player);
        if (res != AGES_OK) return res;
        w.player->ignored.clear();
        if (!w.player->ignored.append(ignored.data() + w.ignored_first, w.ignored_count))
            return AGES_ERR_OUT_OF_MEMORY;
    }

    // Pass 2: what the rebuild created gets its saved state back.
    r.rewind();
    while (r.next_chunk(&chunk)) {
        if (chunk.tag != kActions && chunk.tag != kMappings) continue;
        In in{r, true};
        Player* p = player_of(s, in.get<uint64_t>());
        if (!p) return AGES_ERR_CORRUPT_DATA;
        bool ignore_new = false;
        for (const Pending& w : pending)
            if (w.player == p) ignore_new = w.rebuild != 0 && w.ignore_held != 0;
        const ages_result res =
            chunk.tag == kActions ? load_actions(in, s, *p) : load_mappings(in, s, *p, ignore_new);
        if (res != AGES_OK) return res;
    }

    for (const Pending& w : pending) {
        Player& p = *w.player;
        p.any_key = w.any_key;
        p.rebuild_pending = w.rebuild != 0;
        p.flush_actions_pending = w.flush != 0;
        p.ignore_held_pending = w.ignore_held != 0;
    }
    return AGES_OK;
}

}  // namespace

ages_result save_state(const State& s, const ages_writer* out)
{
    BlobWriter w(s.host, "input", AGES_INPUT_STATE_SCHEMA);
    w.begin_chunk(kPool, kChunkVersion, AGES_CHUNK_REQUIRED);
    s.pool.save(w);
    w.end_chunk();
    for (uint32_t i = 0; i < s.pool.size(); ++i) save_player(w, *s.players[s.pool.index_at(i)]);
    return w.finish(out);
}

ages_result load_state(State& s, const void* blob, uint64_t size)
{
    BlobReader r;
    ages_result res = r.open(blob, size, "input");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_INPUT_STATE_SCHEMA) return AGES_ERR_VERSION;
    destroy_players(s);
    res = load_chunks(s, r);
    if (res != AGES_OK) destroy_players(s);
    return res;
}

ages_result save_remaps(const State& s, const Player& p, const ages_writer* out)
{
    BlobWriter w(s.host, "input", AGES_INPUT_STATE_SCHEMA);
    w.begin_chunk(kRemaps, kChunkVersion, AGES_CHUNK_REQUIRED);
    put_remaps(w, p);
    w.end_chunk();
    return w.finish(out);
}

ages_result load_remaps(State& s, Player& p, const void* blob, uint64_t size)
{
    BlobReader r;
    ages_result res = r.open(blob, size, "input");
    if (res != AGES_OK) return res;
    if (r.schema() != AGES_INPUT_STATE_SCHEMA) return AGES_ERR_VERSION;
    ages_state_chunk chunk;
    if (!r.next_chunk(&chunk) || chunk.tag != kRemaps || chunk.version != kChunkVersion) return AGES_ERR_CORRUPT_DATA;
    In in{r, true};
    uint32_t profile = 0;
    Array<ages_input_remap> loaded(s.host, AGES_MEM_TEMP);
    res = get_remaps(in, &profile, loaded);
    if (res != AGES_OK) return res;
    p.remaps.clear();
    if (!p.remaps.append(loaded.data(), loaded.size())) return AGES_ERR_OUT_OF_MEMORY;
    p.profile_id = profile;
    p.rebuild_pending = true;
    return AGES_OK;
}

}  // namespace input
}  // namespace ages
