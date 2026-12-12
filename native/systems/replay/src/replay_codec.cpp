// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_codec.cpp - classes, image, channel codec, record apply (AGES own code, MIT).
// Spec: docs/systems/replay/DESIGN.md 4.3, 4.5, 5, 11.2. Input to the readers is untrusted.
#include "replay_codec.hpp"

#include "replay_keyframe_policy.hpp"

namespace ages {
namespace replay {

// ---------------------------------------------------------------------------
// Classes
// ---------------------------------------------------------------------------

bool make_class_def(ClassDef* out, uint64_t class_key, const char* name, uint32_t name_len,
                    const ages_replay_channel_desc* channels, uint32_t channel_count) {
    if (channel_count > AGES_REPLAY_MAX_CHANNELS || name_len > kMaxNameLen || (channel_count && !channels)) return false;
    memset(out, 0, sizeof *out);
    out->class_key = class_key;
    if (name_len) memcpy(out->name, name, name_len);
    out->channel_count = channel_count;
    uint32_t row = 0;
    for (uint32_t c = 0; c < channel_count; ++c) {
        const ages_replay_channel_desc& d = channels[c];
        bool ok = false;
        switch (d.kind) {
        case AGES_REPLAY_CHANNEL_TRANSFORM:
            ok = d.size == sizeof(ages_transform) &&
                 (d.interp == AGES_REPLAY_INTERP_STEP || d.interp == AGES_REPLAY_INTERP_TRANSFORM);
            break;
        case AGES_REPLAY_CHANNEL_BYTES:
            ok = d.size >= 1 && d.size <= AGES_REPLAY_MAX_FIXED_BYTES &&
                 (d.interp == AGES_REPLAY_INTERP_STEP || (d.interp == AGES_REPLAY_INTERP_F32 && d.size % 4 == 0));
            break;
        case AGES_REPLAY_CHANNEL_VARBYTES:
            ok = d.size >= 1 && d.size <= AGES_REPLAY_MAX_VAR_BYTES && d.interp == AGES_REPLAY_INTERP_STEP;
            break;
        }
        if (!ok || d.flags) return false;
        for (uint32_t p = 0; p < c; ++p)
            if (channels[p].name_id == d.name_id) return false;
        out->channels[c] = d;
        out->channels[c]._pad0 = 0;
        out->value_offset[c] = row;
        row += (channel_row_bytes(d) + 7u) & ~7u;
    }
    out->row_size = row ? row : 8u;
    return true;
}

bool same_class(const ClassDef& a, const ClassDef& b) {
    return a.class_key == b.class_key && a.channel_count == b.channel_count &&
           memcmp(a.channels, b.channels, a.channel_count * sizeof(ages_replay_channel_desc)) == 0;
}

static bool put_u32(Buf& b, uint32_t v) { return b.append(&v, 4); }
static bool put_u64(Buf& b, uint64_t v) { return b.append(&v, 8); }
static bool put_u8(Buf& b, uint8_t v) { return b.append(&v, 1); }

bool put_class_payload(Buf& out, uint32_t class_index, const ClassDef& def) {
    bool ok = put_uleb(out, class_index) && put_u64(out, def.class_key) &&
              put_str(out, def.name, (uint32_t)strlen(def.name)) && put_u8(out, (uint8_t)def.channel_count);
    for (uint32_t c = 0; ok && c < def.channel_count; ++c) {
        const ages_replay_channel_desc& d = def.channels[c];
        ok = put_u32(out, d.name_id) && put_u8(out, (uint8_t)d.kind) && put_uleb(out, d.size) &&
             put_u8(out, (uint8_t)d.interp);
    }
    return ok;
}

// Parses a CLASS payload (class_index first).
static bool read_class_payload(Reader& r, uint32_t* out_index, ClassDef* out) {
    const uint32_t index = r.uleb32(AGES_REPLAY_MAX_CLASSES - 1);
    const uint64_t key = r.u64();
    const char* name = nullptr;
    uint32_t name_len = 0;
    if (!r.str(&name, &name_len, kMaxNameLen)) return false;
    const uint32_t count = r.u8();
    if (!r.ok || count > AGES_REPLAY_MAX_CHANNELS) return false;
    ages_replay_channel_desc ch[AGES_REPLAY_MAX_CHANNELS];
    memset(ch, 0, sizeof ch);
    for (uint32_t c = 0; c < count; ++c) {
        ch[c].name_id = r.u32();
        ch[c].kind = r.u8();
        ch[c].size = r.uleb32(AGES_REPLAY_MAX_VAR_BYTES);
        ch[c].interp = r.u8();
    }
    if (!r.ok || !make_class_def(out, key, name, name_len, ch, count)) return false;
    *out_index = index;
    return true;
}

// ---------------------------------------------------------------------------
// KeyMap
// ---------------------------------------------------------------------------

static uint64_t hash_key(uint64_t k) {
    k ^= k >> 30; k *= 0xbf58476d1ce4e5b9ull;
    k ^= k >> 27; k *= 0x94d049bb133111ebull;
    return k ^ (k >> 31);
}

bool KeyMap::reserve(uint32_t n) {
    uint32_t cap = keys.count();
    if (cap >= 16 && (uint64_t)n * 2 <= cap) return true;
    uint32_t next = cap ? cap : 16;
    while ((uint64_t)n * 2 > next) {
        if (next >= (1u << 30)) return false;
        next *= 2;
    }
    Array<uint64_t> nk;
    Array<uint32_t> ns;
    nk.b.host = keys.b.host;
    ns.b.host = slots.b.host;
    if (!nk.resize(next) || !ns.resize(next)) { nk.release(); ns.release(); return false; }
    for (uint32_t i = 0; i < cap; ++i) {
        const uint64_t k = keys[i];
        if (!k) continue;
        uint32_t j = (uint32_t)hash_key(k) & (next - 1);
        while (nk[j]) j = (j + 1) & (next - 1);
        nk[j] = k;
        ns[j] = slots[i];
    }
    keys.release();
    slots.release();
    keys = nk;
    slots = ns;
    return true;
}

bool KeyMap::insert(uint64_t key, uint32_t slot) {
    if (!reserve(used + 1)) return false;
    const uint32_t mask = keys.count() - 1;
    uint32_t i = (uint32_t)hash_key(key) & mask;
    while (keys[i]) i = (i + 1) & mask;
    keys[i] = key;
    slots[i] = slot;
    ++used;
    return true;
}

bool KeyMap::find(uint64_t key, uint32_t* out_slot) const {
    if (!used || !key) return false;
    const uint32_t mask = keys.count() - 1;
    for (uint32_t i = (uint32_t)hash_key(key) & mask; keys[i]; i = (i + 1) & mask) {
        if (keys[i] == key) {
            if (out_slot) *out_slot = slots[i];
            return true;
        }
    }
    return false;
}

void KeyMap::erase(uint64_t key) {
    if (!used) return;
    const uint32_t mask = keys.count() - 1;
    uint32_t i = (uint32_t)hash_key(key) & mask;
    while (keys[i] != key) {
        if (!keys[i]) return;
        i = (i + 1) & mask;
    }
    // Backward-shift deletion keeps probe chains intact.
    for (uint32_t j = (i + 1) & mask; keys[j]; j = (j + 1) & mask) {
        const uint32_t home = (uint32_t)hash_key(keys[j]) & mask;
        if (((j - home) & mask) >= ((j - i) & mask)) {
            keys[i] = keys[j];
            slots[i] = slots[j];
            i = j;
        }
    }
    keys[i] = 0;
    --used;
}

void KeyMap::clear() {
    if (keys.count()) memset(keys.data(), 0, (size_t)keys.count() * 8);
    used = 0;
}

void KeyMap::release() {
    keys.release();
    slots.release();
    used = 0;
}

// ---------------------------------------------------------------------------
// Image
// ---------------------------------------------------------------------------

static const uint8_t kEmptyValue[1] = { 0 };

ages_result Image::init(const ages_host_api* h, uint32_t max_obj, uint64_t budget) {
    if (!h || !max_obj || max_obj > AGES_REPLAY_MAX_OBJECTS_HARD) return AGES_ERR_INVALID_ARG;
    host = h;
    max_objects = max_obj;
    memory_budget = budget;
    classes.b.host = h;
    slots.b.host = h;
    stores.b.host = h;
    live_bits.b.host = h;
    keys.keys.b.host = h;
    keys.slots.b.host = h;
    kf_despawned.b.host = h;
    return AGES_OK;
}

static bool charge(Image& img, uint64_t n) {
    if (img.memory_budget && (n > img.memory_budget || img.bytes_used > img.memory_budget - n)) return false;
    img.bytes_used += n;
    return true;
}

ages_result Image::add_class(const ClassDef& def, uint32_t* out_index) {
    if (classes.count() >= AGES_REPLAY_MAX_CLASSES) return AGES_ERR_INVALID_ARG;
    const uint64_t cost = sizeof(ClassDef) + sizeof(ClassStore);
    if (!charge(*this, cost)) return AGES_ERR_OUT_OF_MEMORY;
    ClassStore st = {};
    st.pages.b.host = host;
    st.free_rows.b.host = host;
    st.stride = def.row_size * (staging ? 2u : 1u);
    st.rows_per_page = 65536u / st.stride;
    if (st.rows_per_page < 1) st.rows_per_page = 1;
    if (st.rows_per_page > 256) st.rows_per_page = 256;
    if (!stores.push(st)) { bytes_used -= cost; return AGES_ERR_OUT_OF_MEMORY; }
    if (!classes.push(def)) {
        stores.b.size -= sizeof st;
        bytes_used -= cost;
        return AGES_ERR_OUT_OF_MEMORY;
    }
    if (out_index) *out_index = classes.count() - 1;
    return AGES_OK;
}

static uint8_t* row_ptr(const Image& img, const Slot& s) {
    const ClassStore& st = img.stores[s.class_index];
    return st.pages[s.row / st.rows_per_page] + (size_t)(s.row % st.rows_per_page) * st.stride;
}

static VarBlock** var_ref(const Image& img, uint32_t slot, uint32_t channel, bool staged) {
    const Slot& s = img.slots[slot];
    const ClassDef& d = img.classes[s.class_index];
    return reinterpret_cast<VarBlock**>(row_ptr(img, s) + d.value_offset[channel] + (staged ? d.row_size : 0));
}

static VarBlock* alloc_var(Image& img, uint32_t cap) {
    const uint64_t n = sizeof(VarBlock) + (uint64_t)cap;
    if (!charge(img, n)) return nullptr;
    VarBlock* v = static_cast<VarBlock*>(mem_alloc(img.host, n, AGES_MEM_GENERAL));
    if (!v) { img.bytes_used -= n; return nullptr; }
    v->size = 0;
    v->cap = cap;
    return v;
}

static void free_var(Image& img, VarBlock* v) {
    if (!v) return;
    img.bytes_used -= sizeof(VarBlock) + (uint64_t)v->cap;
    mem_free(img.host, v);
}

static void free_row_vars(Image& img, uint32_t slot) {
    const ClassDef& d = img.classes[img.slots[slot].class_index];
    for (uint32_t c = 0; c < d.channel_count; ++c) {
        if (d.channels[c].kind != AGES_REPLAY_CHANNEL_VARBYTES) continue;
        VarBlock** a = var_ref(img, slot, c, false);
        free_var(img, *a);
        *a = nullptr;
        if (img.staging) {
            VarBlock** b = var_ref(img, slot, c, true);
            free_var(img, *b);
            *b = nullptr;
        }
    }
}

uint32_t Image::lowest_free() const {
    const uint32_t words = live_bits.count();
    for (uint32_t w = 0; w < words; ++w) {
        const uint64_t v = live_bits[w];
        if (v != ~0ull) return w * 64 + (uint32_t)__builtin_ctzll(~v);
    }
    return words * 64;
}

ages_result Image::spawn(uint32_t slot, const ages_replay_spawn& s) {
    if (slot >= max_objects || s.class_index >= classes.count() || !s.key || is_live(slot) || keys.find(s.key, nullptr))
        return AGES_ERR_INVALID_ARG;
    const uint32_t old_slots = slots.count(), old_words = live_bits.count();
    if (slot >= old_slots) {
        const uint64_t grow = (uint64_t)(slot + 1 - old_slots) * sizeof(Slot);
        if (!charge(*this, grow)) return AGES_ERR_OUT_OF_MEMORY;
        if (!slots.resize(slot + 1)) { bytes_used -= grow; return AGES_ERR_OUT_OF_MEMORY; }
    }
    if (slot / 64 >= old_words && !live_bits.resize(slot / 64 + 1)) return AGES_ERR_OUT_OF_MEMORY;
    if (!keys.reserve(keys.used + 1)) return AGES_ERR_OUT_OF_MEMORY;

    ClassStore& st = stores[s.class_index];
    uint32_t row;
    if (st.free_rows.count()) {
        row = st.free_rows[st.free_rows.count() - 1];
        st.free_rows.b.size -= 4;
    } else {
        row = st.rows_used;
        if (row / st.rows_per_page >= st.pages.count()) {
            const uint64_t n = (uint64_t)st.stride * st.rows_per_page;
            if (!charge(*this, n)) return AGES_ERR_OUT_OF_MEMORY;
            uint8_t* page = static_cast<uint8_t*>(mem_alloc(host, n, AGES_MEM_GENERAL));
            if (!page || !st.pages.push(page)) {
                mem_free(host, page);
                bytes_used -= n;
                return AGES_ERR_OUT_OF_MEMORY;
            }
        }
        // Reserve now so that despawn can never fail.
        if (!st.free_rows.b.reserve((uint64_t)(row + 1) * 4)) return AGES_ERR_OUT_OF_MEMORY;
        ++st.rows_used;
    }

    Slot& sl = slots[slot];
    memset(&sl, 0, sizeof sl);
    sl.key = s.key;
    sl.parent_key = s.parent_key;
    sl.class_index = s.class_index;
    sl.owner = s.owner;
    sl.row = row;
    sl.flags = kSlotLive;
    memset(row_ptr(*this, sl), 0, st.stride);
    live_bits[slot / 64] |= 1ull << (slot % 64);
    keys.insert(s.key, slot); // cannot fail: reserved above
    ++live_count;

    if (staging) {
        const ClassDef& d = classes[s.class_index];
        for (uint32_t c = 0; c < d.channel_count; ++c) {
            if (d.channels[c].kind != AGES_REPLAY_CHANNEL_VARBYTES) continue;
            VarBlock* v = alloc_var(*this, d.channels[c].size);
            if (!v) { despawn(slot); return AGES_ERR_OUT_OF_MEMORY; }
            *var_ref(*this, slot, c, true) = v;
        }
    }
    return AGES_OK;
}

ages_result Image::despawn(uint32_t slot) {
    if (!is_live(slot)) return AGES_ERR_NOT_FOUND;
    free_row_vars(*this, slot);
    Slot& s = slots[slot];
    keys.erase(s.key);
    stores[s.class_index].free_rows.push(s.row); // capacity reserved at spawn
    live_bits[slot / 64] &= ~(1ull << (slot % 64));
    s.flags = 0;
    s.staged_mask = 0;
    --live_count;
    return AGES_OK;
}

uint8_t* Image::value(uint32_t slot, uint32_t channel) {
    const Slot& s = slots[slot];
    return row_ptr(*this, s) + classes[s.class_index].value_offset[channel];
}

uint8_t* Image::staged(uint32_t slot, uint32_t channel) {
    return value(slot, channel) + classes[slots[slot].class_index].row_size;
}

VarBlock* Image::staged_var(uint32_t slot, uint32_t channel) { return *var_ref(*this, slot, channel, true); }

ages_result Image::reserve_var(uint32_t slot, uint32_t channel, uint32_t cap) {
    VarBlock** ref = var_ref(*this, slot, channel, false);
    VarBlock* v = *ref;
    if (v && v->cap >= cap) return AGES_OK;
    if (!cap) return AGES_OK;
    const uint32_t max = classes[slots[slot].class_index].channels[channel].size;
    uint32_t want = v ? (v->cap > max / 2 ? max : v->cap * 2) : cap;
    if (want < cap) want = cap;
    VarBlock* n = alloc_var(*this, want);
    if (!n) return AGES_ERR_OUT_OF_MEMORY;
    if (v) {
        n->size = v->size;
        memcpy(n + 1, v + 1, v->size);
        free_var(*this, v);
    }
    *ref = n;
    return AGES_OK;
}

ages_result Image::set_var(uint32_t slot, uint32_t channel, const void* data, uint32_t size) {
    const ages_result rc = reserve_var(slot, channel, size);
    if (rc != AGES_OK) return rc;
    VarBlock* v = *var_ref(*this, slot, channel, false);
    if (!v) return AGES_OK; // size 0 and never written
    if (size) memcpy(v + 1, data, size);
    v->size = size;
    return AGES_OK;
}

const uint8_t* Image::get_var(uint32_t slot, uint32_t channel, uint32_t* out_size) const {
    const VarBlock* v = *var_ref(*this, slot, channel, false);
    if (out_size) *out_size = v ? v->size : 0;
    return v ? reinterpret_cast<const uint8_t*>(v + 1) : kEmptyValue;
}

void Image::reset() {
    for (uint32_t i = 0; i < slots.count(); ++i)
        if (slots[i].flags & kSlotLive) free_row_vars(*this, i);
    bytes_used -= (uint64_t)slots.count() * sizeof(Slot);
    slots.b.clear();
    live_bits.b.clear();
    keys.clear();
    kf_despawned.b.clear();
    live_count = 0;
    for (uint32_t i = 0; i < stores.count(); ++i) {
        stores[i].free_rows.b.clear();
        stores[i].rows_used = 0;
    }
}

void Image::release() {
    if (!host) return;
    reset();
    for (uint32_t i = 0; i < stores.count(); ++i) {
        ClassStore& st = stores[i];
        for (uint32_t p = 0; p < st.pages.count(); ++p) mem_free(host, st.pages[p]);
        st.pages.release();
        st.free_rows.release();
    }
    stores.release();
    classes.release();
    slots.release();
    live_bits.release();
    keys.release();
    kf_despawned.release();
    bytes_used = 0;
}

// ---------------------------------------------------------------------------
// Channel codec
// ---------------------------------------------------------------------------

static bool same8(const uint8_t* a, const uint8_t* b) {
    uint64_t x, y;
    memcpy(&x, a, 8);
    memcpy(&y, b, 8);
    return x == y;
}

// XOR_RLE pairs for cur[0, size) against prev[0, prev_len) zero-extended. Gives up (returns
// 0) once it is no shorter than `size`; returns -1 on allocation failure.
static int xor_rle(Buf& out, const uint8_t* prev, uint32_t prev_len, const uint8_t* cur, uint32_t size) {
    const uint64_t start = out.size;
    uint32_t i = 0;
    auto equal = [&](uint32_t k) { return cur[k] == (k < prev_len ? prev[k] : 0); };
    while (i < size) {
        const uint32_t zstart = i;
        while (i + 8 <= size && i + 8 <= prev_len && same8(prev + i, cur + i)) i += 8;
        while (i < size && equal(i)) ++i;
        const uint32_t lstart = i;
        while (i < size) {
            if (!equal(i)) { ++i; continue; }
            // A literal run ends at three equal bytes (a new pair costs two) or at the end.
            uint32_t j = i;
            while (j < size && j - i < 3 && equal(j)) ++j;
            if (j - i >= 3 || j == size) break;
            i = j;
        }
        const uint32_t lit = i - lstart;
        if (!put_uleb(out, lstart - zstart) || !put_uleb(out, lit) || !out.reserve(out.size + lit)) return -1;
        for (uint32_t k = lstart; k < i; ++k) out.data[out.size++] = (uint8_t)(cur[k] ^ (k < prev_len ? prev[k] : 0));
        if (out.size - start >= size) { out.size = start; return 0; }
    }
    return 1;
}

bool encode_value(Buf& out, const uint8_t* prev, const uint8_t* cur, uint32_t size) {
    const uint64_t at = out.size;
    if (!put_u8(out, AGES_REPLAY_ENC_XOR_RLE)) return false;
    const int r = xor_rle(out, prev, size, cur, size);
    if (r < 0) return false;
    if (r) return true;
    out.data[at] = AGES_REPLAY_ENC_RAW;
    return out.append(cur, size);
}

bool encode_var_value(Buf& out, const uint8_t* prev, uint32_t prev_len, const uint8_t* cur, uint32_t cur_len) {
    const uint64_t at = out.size;
    if (!put_u8(out, AGES_REPLAY_ENC_XOR_RLE) || !put_uleb(out, cur_len)) return false;
    const int r = xor_rle(out, prev, prev_len, cur, cur_len);
    if (r < 0) return false;
    if (r) return true;
    out.data[at] = AGES_REPLAY_ENC_RAW;
    return out.append(cur, cur_len);
}

// Applies XOR_RLE pairs covering exactly `size` bytes.
static bool unxor_rle(Reader& r, uint8_t* inout, uint32_t size) {
    uint32_t at = 0;
    while (at < size) {
        const uint32_t zero = r.uleb32(size - at);
        const uint32_t lit = r.uleb32(size - at - zero);
        if (!r.ok || zero + lit == 0) return false;
        const uint8_t* p = r.bytes(lit);
        if (!p) return false;
        at += zero;
        for (uint32_t k = 0; k < lit; ++k) inout[at + k] ^= p[k];
        at += lit;
    }
    return true;
}

ages_result decode_value(Reader& r, uint8_t* inout, uint32_t size) {
    const uint8_t enc = r.u8();
    if (!r.ok) return AGES_ERR_CORRUPT_DATA;
    if (enc == AGES_REPLAY_ENC_RAW) {
        const uint8_t* p = r.bytes(size);
        if (!p) return AGES_ERR_CORRUPT_DATA;
        memcpy(inout, p, size);
        return AGES_OK;
    }
    if (enc == AGES_REPLAY_ENC_XOR_RLE && unxor_rle(r, inout, size)) return AGES_OK;
    return AGES_ERR_CORRUPT_DATA;
}

static ages_result decode_var_value(Reader& r, Image& img, uint32_t slot, uint32_t channel, uint32_t max) {
    const uint8_t enc = r.u8();
    const uint32_t len = r.uleb32(max);
    if (!r.ok || (enc != AGES_REPLAY_ENC_RAW && enc != AGES_REPLAY_ENC_XOR_RLE)) return AGES_ERR_CORRUPT_DATA;
    uint32_t old = 0;
    img.get_var(slot, channel, &old);
    if (enc == AGES_REPLAY_ENC_RAW) {
        const uint8_t* p = r.bytes(len);
        if (!p) return AGES_ERR_CORRUPT_DATA;
        return img.set_var(slot, channel, p, len);
    }
    const ages_result rc = img.reserve_var(slot, channel, len);
    if (rc != AGES_OK) return rc;
    VarBlock* v = *var_ref(img, slot, channel, false);
    if (!v) return AGES_OK; // len == 0, never written: there are no pairs
    uint8_t* d = reinterpret_cast<uint8_t*>(v + 1);
    if (len > old) memset(d + old, 0, len - old);
    v->size = len;
    return unxor_rle(r, d, len) ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

// ---------------------------------------------------------------------------
// Record writers
// ---------------------------------------------------------------------------

uint64_t record_begin(Buf& out, uint8_t kind) { return put_u8(out, kind) ? out.size : UINT64_MAX; }

bool record_end(Buf& out, uint64_t at) {
    const uint64_t len = out.size - at;
    uint8_t leb[10];
    uint32_t n = 0;
    uint64_t v = len;
    do {
        const uint8_t b = v & 0x7f;
        v >>= 7;
        leb[n++] = v ? (uint8_t)(b | 0x80) : b;
    } while (v);
    if (!out.reserve(out.size + n)) return false;
    memmove(out.data + at + n, out.data + at, (size_t)len);
    memcpy(out.data + at, leb, n);
    out.size += n;
    return true;
}

bool write_class_record(Buf& out, uint32_t class_index, const ClassDef& def) {
    const uint64_t at = record_begin(out, AGES_REPLAY_REC_CLASS);
    return at != UINT64_MAX && put_class_payload(out, class_index, def) && record_end(out, at);
}

bool put_spawn_payload(Buf& out, uint32_t oid, const Slot& s) {
    return put_uleb(out, oid) && put_u64(out, s.key) && put_u64(out, s.parent_key) &&
           put_uleb(out, s.class_index) && put_uleb(out, s.owner);
}

bool write_spawn_record(Buf& out, uint32_t oid, const Slot& s) {
    const uint64_t at = record_begin(out, AGES_REPLAY_REC_SPAWN);
    return at != UINT64_MAX && put_spawn_payload(out, oid, s) && record_end(out, at);
}

bool write_despawn_record(Buf& out, uint32_t oid) {
    const uint64_t at = record_begin(out, AGES_REPLAY_REC_DESPAWN);
    return at != UINT64_MAX && put_uleb(out, oid) && record_end(out, at);
}

bool write_event_record(Buf& out, uint32_t oid_plus1, uint32_t name_id, uint32_t flags, const void* data, uint32_t size) {
    const uint64_t at = record_begin(out, AGES_REPLAY_REC_EVENT);
    return at != UINT64_MAX && put_uleb(out, oid_plus1) && put_u32(out, name_id) && put_uleb(out, flags) &&
           put_uleb(out, size) && out.append(data, size) && record_end(out, at);
}

bool write_segment_record(Buf& out, uint32_t segment_index, const char* name, uint32_t len) {
    const uint64_t at = record_begin(out, AGES_REPLAY_REC_SEGMENT);
    return at != UINT64_MAX && put_uleb(out, segment_index) && put_str(out, name, len) && record_end(out, at);
}

// ---------------------------------------------------------------------------
// STATE records from staged values
// ---------------------------------------------------------------------------

uint64_t state_bound(Image& img, uint32_t slot) {
    const Slot& s = img.slots[slot];
    if (!s.staged_mask) return 0;
    const ClassDef& d = img.classes[s.class_index];
    uint64_t n = 32; // kind, length, oid, flags, mask
    for (uint32_t m = s.staged_mask; m; m &= m - 1) {
        const uint32_t c = (uint32_t)__builtin_ctz(m);
        const uint32_t size = d.channels[c].kind == AGES_REPLAY_CHANNEL_VARBYTES ? img.staged_var(slot, c)->size
                                                                                : d.channels[c].size;
        n += (uint64_t)size + 32; // enc, length, one XOR_RLE pair of slack
    }
    return n;
}

static bool encode_slot(Image& img, uint32_t slot, Buf& out, uint32_t* io_records, bool spawn) {
    Slot& s = img.slots[slot];
    const ClassDef& d = img.classes[s.class_index];
    uint32_t mask = s.staged_mask;
    if (!spawn) {
        for (uint32_t m = s.staged_mask; m; m &= m - 1) {
            const uint32_t c = (uint32_t)__builtin_ctz(m);
            if (d.channels[c].kind == AGES_REPLAY_CHANNEL_VARBYTES) {
                const VarBlock* v = img.staged_var(slot, c);
                uint32_t old = 0;
                const uint8_t* prev = img.get_var(slot, c, &old);
                if (old == v->size && memcmp(prev, v + 1, old) == 0) mask &= ~(1u << c);
            } else if (memcmp(img.value(slot, c), img.staged(slot, c), d.channels[c].size) == 0) {
                mask &= ~(1u << c);
            }
        }
    }
    const uint8_t teleport = (s.flags & kSlotTeleport) ? 1 : 0;
    s.staged_mask = 0;
    s.flags &= ~kSlotTeleport;
    if (!mask) return true;

    const uint64_t at = record_begin(out, AGES_REPLAY_REC_STATE);
    if (at == UINT64_MAX || !put_uleb(out, slot) || !put_u8(out, teleport) || !put_uleb(out, mask)) return false;
    for (uint32_t m = mask; m; m &= m - 1) {
        const uint32_t c = (uint32_t)__builtin_ctz(m);
        if (d.channels[c].kind == AGES_REPLAY_CHANNEL_VARBYTES) {
            const VarBlock* v = img.staged_var(slot, c);
            const uint8_t* cur = reinterpret_cast<const uint8_t*>(v + 1);
            uint32_t old = 0;
            const uint8_t* prev = img.get_var(slot, c, &old);
            const bool ok = spawn ? put_u8(out, AGES_REPLAY_ENC_RAW) && put_uleb(out, v->size) && out.append(cur, v->size)
                                  : encode_var_value(out, prev, old, cur, v->size);
            if (!ok || img.set_var(slot, c, cur, v->size) != AGES_OK) return false;
        } else {
            const uint32_t size = d.channels[c].size;
            const bool ok = spawn ? put_u8(out, AGES_REPLAY_ENC_RAW) && out.append(img.staged(slot, c), size)
                                  : encode_value(out, img.value(slot, c), img.staged(slot, c), size);
            if (!ok) return false;
            memcpy(img.value(slot, c), img.staged(slot, c), size);
        }
    }
    s.written_mask |= mask;
    s.dirty_since_keyframe = 1;
    ++*io_records;
    return record_end(out, at);
}

bool encode_slot_update(Image& img, uint32_t slot, Buf& out, uint32_t* io_records) {
    return encode_slot(img, slot, out, io_records, false);
}
bool encode_slot_spawn(Image& img, uint32_t slot, Buf& out, uint32_t* io_records) {
    return encode_slot(img, slot, out, io_records, true);
}

// ---------------------------------------------------------------------------
// Record apply (DESIGN 11.2)
// ---------------------------------------------------------------------------

static ages_result bad_to_corrupt(ages_result rc) { return rc == AGES_ERR_OUT_OF_MEMORY ? rc : AGES_ERR_CORRUPT_DATA; }

// Defines class `index`, or checks it against the existing definition (a player re-reads
// definitions after a seek).
static ages_result define_class(Image& img, uint32_t index, const ClassDef& def) {
    if (index < img.classes.count()) return same_class(img.classes[index], def) ? AGES_OK : AGES_ERR_CORRUPT_DATA;
    if (index != img.classes.count()) return AGES_ERR_CORRUPT_DATA;
    const ages_result rc = img.add_class(def, nullptr);
    return rc == AGES_OK ? rc : bad_to_corrupt(rc);
}

struct SpawnRead {
    uint32_t oid;
    ages_replay_spawn s;
};

static bool read_spawn(Reader& r, uint32_t max_objects, SpawnRead* out) {
    out->oid = r.uleb32(max_objects - 1);
    out->s.key = r.u64();
    out->s.parent_key = r.u64();
    out->s.class_index = r.uleb32(AGES_REPLAY_MAX_CLASSES - 1);
    out->s.owner = r.uleb32(0xffffffffu);
    return r.ok && out->s.key != 0;
}

ages_result apply_record(Image& img, const RecordView& rec, ApplySink* sink) {
    Reader r(rec.payload, rec.size);
    ages_result rc = AGES_OK;
    switch (rec.kind) {
    case AGES_REPLAY_REC_CLASS: {
        ClassDef def;
        uint32_t index = 0;
        if (!read_class_payload(r, &index, &def) || r.remaining()) return AGES_ERR_CORRUPT_DATA;
        return define_class(img, index, def);
    }
    case AGES_REPLAY_REC_SPAWN: {
        SpawnRead sp;
        if (!read_spawn(r, img.max_objects, &sp) || r.remaining()) return AGES_ERR_CORRUPT_DATA;
        rc = img.spawn(sp.oid, sp.s);
        if (rc != AGES_OK) return bad_to_corrupt(rc);
        if (sink) sink->on_spawn(sp.oid, sp.s);
        return AGES_OK;
    }
    case AGES_REPLAY_REC_DESPAWN: {
        const uint32_t oid = r.uleb32(img.max_objects - 1);
        if (!r.ok || r.remaining() || !img.is_live(oid)) return AGES_ERR_CORRUPT_DATA;
        const uint64_t key = img.slots[oid].key;
        img.despawn(oid);
        if (sink) sink->on_despawn(oid, key);
        return AGES_OK;
    }
    case AGES_REPLAY_REC_STATE: {
        const uint32_t oid = r.uleb32(img.max_objects - 1);
        const uint8_t flags = r.u8();
        const uint32_t mask = r.uleb32(0xffffffffu);
        if (!r.ok || !img.is_live(oid)) return AGES_ERR_CORRUPT_DATA;
        const ClassDef& d = img.classes[img.slots[oid].class_index];
        if (d.channel_count < 32 && (mask >> d.channel_count)) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t m = mask; m; m &= m - 1) {
            const uint32_t c = (uint32_t)__builtin_ctz(m);
            rc = d.channels[c].kind == AGES_REPLAY_CHANNEL_VARBYTES
                     ? decode_var_value(r, img, oid, c, d.channels[c].size)
                     : decode_value(r, img.value(oid, c), d.channels[c].size);
            if (rc != AGES_OK) return rc;
        }
        if (r.remaining()) return AGES_ERR_CORRUPT_DATA;
        img.slots[oid].written_mask |= mask;
        if (sink) sink->on_state(oid, mask, (flags & 1) != 0);
        return AGES_OK;
    }
    case AGES_REPLAY_REC_EVENT: {
        const uint32_t oid_plus1 = r.uleb32(img.max_objects);
        const uint32_t name_id = r.u32();
        const uint32_t flags = r.uleb32(0xffffffffu);
        const uint32_t size = r.uleb32(AGES_REPLAY_MAX_EVENT_BYTES);
        const uint8_t* data = r.bytes(size);
        if (!r.ok || r.remaining() || (oid_plus1 && !img.is_live(oid_plus1 - 1))) return AGES_ERR_CORRUPT_DATA;
        if (sink) sink->on_event(oid_plus1, name_id, flags, data, size);
        return AGES_OK;
    }
    case AGES_REPLAY_REC_SEGMENT: {
        const uint32_t index = r.uleb32(AGES_REPLAY_MAX_SEGMENTS);
        const char* name = nullptr;
        uint32_t len = 0;
        if (!r.str(&name, &len, kMaxNameLen) || r.remaining()) return AGES_ERR_CORRUPT_DATA;
        if (sink) sink->on_segment(index, name, len);
        return AGES_OK;
    }
    default: // FRAME_META and future kinds
        return AGES_OK;
    }
}

// ---------------------------------------------------------------------------
// Keyframe image (DESIGN 4.5)
// ---------------------------------------------------------------------------

bool put_raw_state(Buf& out, const Image& img, uint32_t slot, uint32_t mask) {
    const ClassDef& d = img.classes[img.slots[slot].class_index];
    if (!put_uleb(out, mask)) return false;
    for (uint32_t m = mask; m; m &= m - 1) {
        const uint32_t c = (uint32_t)__builtin_ctz(m);
        if (d.channels[c].kind == AGES_REPLAY_CHANNEL_VARBYTES) {
            uint32_t len = 0;
            const uint8_t* p = img.get_var(slot, c, &len);
            if (!put_uleb(out, len) || !out.append(p, len)) return false;
        } else {
            // value() is non-const only to hand out a writable row pointer.
            if (!out.append(const_cast<Image&>(img).value(slot, c), d.channels[c].size)) return false;
        }
    }
    return true;
}

ages_result write_keyframe(const Image& img, uint32_t kind, const ages_replay_keyframe_prefix& prefix,
                           uint32_t segment_index, const char* segment_name, Buf& out) {
    KeyframeWriter w;
    ages_result rc = w.begin(img, kind, prefix, segment_index, segment_name, out);
    while (rc == AGES_OK && !w.done()) rc = w.step(img, out, 1u << 20);
    return rc;
}

// Walks the object section; applies it when `apply`, else only checks the structure.
static ages_result read_objects(Image& img, Reader& r, uint32_t count, bool delta, bool apply, ApplySink* sink) {
    for (uint32_t i = 0; i < count; ++i) {
        SpawnRead sp;
        if (!read_spawn(r, img.max_objects, &sp) || sp.s.class_index >= img.classes.count()) return AGES_ERR_CORRUPT_DATA;
        const ClassDef& d = img.classes[sp.s.class_index];
        const uint32_t mask = r.uleb32(0xffffffffu);
        if (!r.ok || (d.channel_count < 32 && (mask >> d.channel_count))) return AGES_ERR_CORRUPT_DATA;
        if (apply) {
            if (delta && img.is_live(sp.oid)) {
                Slot& s = img.slots[sp.oid];
                if (s.key != sp.s.key || s.class_index != sp.s.class_index) return AGES_ERR_CORRUPT_DATA;
                s.owner = sp.s.owner;
                s.parent_key = sp.s.parent_key;
            } else {
                const ages_result rc = img.spawn(sp.oid, sp.s);
                if (rc != AGES_OK) return bad_to_corrupt(rc);
                if (sink) sink->on_spawn(sp.oid, sp.s);
            }
        }
        for (uint32_t m = mask; m; m &= m - 1) {
            const uint32_t c = (uint32_t)__builtin_ctz(m);
            const bool var = d.channels[c].kind == AGES_REPLAY_CHANNEL_VARBYTES;
            const uint32_t len = var ? r.uleb32(d.channels[c].size) : d.channels[c].size;
            const uint8_t* p = r.bytes(len);
            if (!p) return AGES_ERR_CORRUPT_DATA;
            if (!apply) continue;
            if (var) {
                const ages_result rc = img.set_var(sp.oid, c, p, len);
                if (rc != AGES_OK) return rc;
            } else {
                memcpy(img.value(sp.oid, c), p, len);
            }
        }
        if (apply) {
            img.slots[sp.oid].written_mask |= mask;
            if (sink) sink->on_state(sp.oid, mask, false);
        }
    }
    return AGES_OK;
}

ages_result apply_keyframe(Image& img, const void* payload, uint64_t size,
                           ages_replay_keyframe_prefix* out_prefix, ApplySink* sink) {
    if (!payload || size < sizeof(ages_replay_keyframe_prefix)) return AGES_ERR_CORRUPT_DATA;
    ages_replay_keyframe_prefix prefix;
    memcpy(&prefix, payload, sizeof prefix);
    if (prefix.kind != AGES_REPLAY_KEYF_FULL && prefix.kind != AGES_REPLAY_KEYF_DELTA) return AGES_ERR_CORRUPT_DATA;
    const bool delta = prefix.kind == AGES_REPLAY_KEYF_DELTA;
    Reader r(static_cast<const uint8_t*>(payload) + sizeof prefix, size - sizeof prefix);

    if (!delta) img.reset();
    const uint32_t class_count = r.uleb32(AGES_REPLAY_MAX_CLASSES);
    for (uint32_t i = 0; r.ok && i < class_count; ++i) {
        ClassDef def;
        uint32_t index = 0;
        if (!read_class_payload(r, &index, &def) || index != i) return AGES_ERR_CORRUPT_DATA;
        const ages_result rc = define_class(img, index, def);
        if (rc != AGES_OK) return rc;
    }
    const uint32_t segment = r.uleb32(AGES_REPLAY_MAX_SEGMENTS);
    const char* name = nullptr;
    uint32_t name_len = 0;
    if (!r.str(&name, &name_len, kMaxNameLen)) return AGES_ERR_CORRUPT_DATA;
    const uint32_t count = r.uleb32(img.max_objects);
    if (!r.ok) return AGES_ERR_CORRUPT_DATA;
    if (sink) sink->on_segment(segment, name, name_len);

    // The despawned list follows the objects but applies first (a slot can be reused).
    const Reader objects = r;
    ages_result rc = read_objects(img, r, count, delta, false, nullptr);
    if (rc != AGES_OK) return rc;
    const uint32_t gone = r.uleb32(delta ? img.max_objects : 0);
    for (uint32_t i = 0; r.ok && i < gone; ++i) {
        const uint32_t oid = r.uleb32(img.max_objects - 1);
        if (!r.ok || !img.is_live(oid)) return AGES_ERR_CORRUPT_DATA;
        const uint64_t key = img.slots[oid].key;
        img.despawn(oid);
        if (sink) sink->on_despawn(oid, key);
    }
    if (!r.ok || r.remaining()) return AGES_ERR_CORRUPT_DATA;
    Reader again = objects;
    rc = read_objects(img, again, count, delta, true, sink);
    if (rc != AGES_OK) return rc;
    if (out_prefix) *out_prefix = prefix;
    return AGES_OK;
}

} // namespace replay
} // namespace ages
