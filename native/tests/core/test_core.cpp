// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include <math.h>
#include <string.h>

#include "../test_support.hpp"
#include "ages/core/core.hpp"

namespace {

struct Sink {
    ages::Array<uint8_t> bytes;
    static ages_result AGES_CALL write(void* user, const void* data, uint64_t size)
    {
        Sink* s = static_cast<Sink*>(user);
        return s->bytes.append(static_cast<const uint8_t*>(data), uint32_t(size)) ? AGES_OK : AGES_ERR_OUT_OF_MEMORY;
    }
};

ages_result finish(ages::BlobWriter& w, Sink& sink)
{
    const ages_writer out = {&sink, Sink::write};
    sink.bytes.clear();
    return w.finish(&out);
}

void test_array(const ages::Host& host)
{
    ages::Array<uint32_t> a(host);
    for (uint32_t i = 0; i < 100; ++i) CHECK(a.push(i));
    CHECK(a.push(a[0]) && a.back() == 0);  // aliasing push across a grow
    a.pop();
    CHECK(a.insert(0, 500) && a[0] == 500 && a[1] == 0 && a.size() == 101);
    a.remove_at(0);
    CHECK(a[0] == 0 && a.size() == 100);
    a.remove_swap(0);
    CHECK(a[0] == 99 && a.size() == 99);
    CHECK(a.resize(200) && a[199] == 0 && a.size() == 200);
    ages::Array<uint32_t> b(host);
    a.swap(b);
    CHECK(a.size() == 0 && b.size() == 200);
}

void test_handle_pool(const ages::Host& host)
{
    ages::HandlePool pool(host);
    const uint64_t a = pool.alloc(), b = pool.alloc(), c = pool.alloc();
    CHECK(a == ((1ull << 32) | 1) && b == ((1ull << 32) | 2) && c == ((1ull << 32) | 3));
    CHECK(!pool.valid(AGES_NULL_ID) && !pool.valid(1) && !pool.valid(a + 100));
    CHECK(pool.free(b) && !pool.valid(b) && !pool.free(b));  // stale
    CHECK(pool.size() == 2 && pool.id_at(0) == a && pool.id_at(1) == c);
    const uint64_t b2 = pool.alloc();
    CHECK(b2 == ((2ull << 32) | 2) && !pool.valid(b));
    CHECK(pool.id_at(0) == a && pool.id_at(1) == b2 && pool.id_at(2) == c);  // index order

    // Random churn against a reference, then a save/load that must keep allocating identically.
    ages::Rng rng(7);
    ages::Array<uint64_t> live(host);
    CHECK(live.push(a) && live.push(b2) && live.push(c));
    for (int i = 0; i < 20000; ++i) {
        if (live.size() == 0 || rng.next_below(5) < 3) {
            const uint64_t id = pool.alloc();
            CHECK(id && live.push(id));
        } else {
            const uint32_t k = rng.next_below(live.size());
            CHECK(pool.free(live[k]) && !pool.valid(live[k]));
            live.remove_swap(k);
        }
    }
    CHECK(pool.size() == live.size());
    for (uint64_t id : live) CHECK(pool.valid(id));
    for (uint32_t i = 1; i < pool.size(); ++i) CHECK(pool.index_at(i - 1) < pool.index_at(i));

    Sink sink = {ages::Array<uint8_t>(host)};
    {
        ages::BlobWriter w(host, "t", 1);
        CHECK(w.begin_chunk(1, 1) && pool.save(w) && w.end_chunk() && finish(w, sink) == AGES_OK);
    }
    ages::HandlePool copy(host);
    ages::BlobReader r;
    ages_state_chunk chunk;
    CHECK(r.open(sink.bytes.data(), sink.bytes.size(), "t") == AGES_OK && r.next_chunk(&chunk));
    CHECK(copy.load(r) == AGES_OK && r.remaining() == 0 && copy.size() == pool.size());
    for (uint32_t i = 0; i < pool.size(); ++i) CHECK(copy.id_at(i) == pool.id_at(i));
    for (int i = 0; i < 5000; ++i) CHECK(copy.alloc() == pool.alloc());

    ages::HandlePool small(host, 2);
    CHECK(small.alloc() && small.alloc() && small.alloc() == AGES_NULL_ID);
    CHECK(r.open(sink.bytes.data(), sink.bytes.size(), "t") == AGES_OK && r.next_chunk(&chunk));
    CHECK(small.load(r) == AGES_ERR_CORRUPT_DATA && small.size() == 0);  // over its limit

    // An unordered pool hands out the same ids, counts the same and loads the
    // same blob; it only keeps no sorted list.
    ages::HandlePool loose(host, ages::HandlePool::kDefaultMaxSlots, false), ref(host);
    CHECK(!loose.ordered() && ref.ordered());
    CHECK(r.open(sink.bytes.data(), sink.bytes.size(), "t") == AGES_OK && r.next_chunk(&chunk));
    CHECK(loose.load(r) == AGES_OK);
    CHECK(r.open(sink.bytes.data(), sink.bytes.size(), "t") == AGES_OK && r.next_chunk(&chunk));
    CHECK(ref.load(r) == AGES_OK && loose.size() == ref.size());
    for (int i = 0; i < 5000; ++i) {
        const uint64_t id = ref.alloc();
        CHECK(loose.alloc() == id);
        if (i % 3 == 0) CHECK(ref.free(id) && loose.free(id) && !loose.valid(id) && !loose.free(id));
    }
    CHECK(loose.size() == ref.size());
    loose.clear();
    CHECK(loose.size() == 0 && !loose.ordered() && loose.alloc() == ((1ull << 32) | 1));
}

void test_hash_map(const ages::Host& host)
{
    ages::HashMap64 map(host);
    uint32_t v = 0;
    CHECK(!map.find(0, &v) && !map.erase(0));
    CHECK(map.set(0, 5) && map.find(0, &v) && v == 5 && map.set(0, 6) && map.find(0, &v) && v == 6 && map.size() == 1);
    map.clear();
    static uint32_t ref[512];  // key -> value + 1
    ages::Rng rng(11);
    uint32_t count = 0;
    for (int i = 0; i < 100000; ++i) {
        const uint32_t k = rng.next_below(512);
        const uint64_t key = uint64_t(k) * 0x9E3779B97F4A7C15ull;
        if (rng.next_below(2)) {
            const uint32_t value = rng.next_below(1000);
            CHECK(map.set(key, value));
            count += ref[k] == 0;
            ref[k] = value + 1;
        } else {
            CHECK(map.erase(key) == (ref[k] != 0));
            count -= ref[k] != 0;
            ref[k] = 0;
        }
        CHECK(map.size() == count);
    }
    for (uint32_t k = 0; k < 512; ++k) {
        const bool found = map.find(uint64_t(k) * 0x9E3779B97F4A7C15ull, &v);
        CHECK(found == (ref[k] != 0) && (!found || v + 1 == ref[k]));
    }
}

// The sliced crc32 against the one-bit-at-a-time definition, for every length and
// alignment around its 8-byte step, and split into two calls through the seed.
uint32_t crc32_reference(const uint8_t* p, size_t size)
{
    uint32_t c = ~0u;
    for (size_t i = 0; i < size; ++i) {
        c ^= p[i];
        for (int k = 0; k < 8; ++k) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    }
    return ~c;
}

void test_crc32()
{
    uint8_t data[300];
    ages::Rng rng(32);
    for (uint8_t& b : data) b = uint8_t(rng.next_below(256));
    for (size_t at = 0; at < 8; ++at)
        for (size_t size = 0; size + at <= sizeof data; size += size < 40 ? 1 : 13) {
            const uint32_t want = crc32_reference(data + at, size);
            CHECK(ages::crc32(data + at, size) == want);
            const size_t cut = size ? rng.next_below(uint32_t(size)) : 0;
            CHECK(ages::crc32(data + at + cut, size - cut, ages::crc32(data + at, cut)) == want);
        }
}

void test_blob(const ages::Host& host)
{
    CHECK(ages::crc32("123456789", 9) == 0xCBF43926u);
    // Long inputs take a different path: compare every length class with the
    // definition, at several alignments and seeds.
    uint8_t bytes[1200];
    ages::Rng fill(5);
    for (uint8_t& b : bytes) b = uint8_t(fill.next_below(256));
    uint32_t wrong = 0;
    for (uint32_t size = 0; size <= 1100; ++size) {
        const uint32_t at = size % 19, seed = size % 3 ? size * 0x9E3779B9u : 0u;
        uint32_t c = ~seed;
        for (uint32_t i = 0; i < size; ++i) {
            c ^= bytes[at + i];
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
        wrong += ages::crc32(bytes + at, size, seed) != ~c;
    }
    CHECK(wrong == 0);
    Sink sink = {ages::Array<uint8_t>(host)};
    const uint32_t values[3] = {10, 20, 30};
    {
        ages::BlobWriter w(host, "demo", 3);
        CHECK(w.begin_chunk(AGES_FOURCC('A', 'A', 'A', 'A'), 2, AGES_CHUNK_REQUIRED));
        CHECK(w.put(uint32_t(3)) && w.write(values, sizeof values) && w.end_chunk());
        CHECK(w.begin_chunk(AGES_FOURCC('B', 'B', 'B', 'B'), 1) && w.put(uint8_t(7)) && w.end_chunk());
        CHECK(finish(w, sink) == AGES_OK);
    }
    CHECK(sink.bytes.size() == 48 + 24 + 16 + 24 + 8);
    ages::BlobReader r;
    ages_state_chunk chunk;
    CHECK(r.open(sink.bytes.data(), sink.bytes.size(), "demo") == AGES_OK && r.schema() == 3);
    CHECK(r.next_chunk(&chunk) && chunk.version == 2 && chunk.size == 16 && chunk.flags == AGES_CHUNK_REQUIRED);
    uint32_t n = 0;
    ages::Array<uint32_t> got(host);
    CHECK(r.get(&n) == AGES_OK && n == 3);
    CHECK(r.read_array(&got, 1000000) == AGES_ERR_CORRUPT_DATA && got.capacity() == 0);  // no huge allocation
    CHECK(r.read_array(&got, n) == AGES_OK && got[2] == 30 && r.remaining() == 0);
    CHECK(r.get(&n) == AGES_ERR_CORRUPT_DATA);  // past the chunk end
    uint8_t b = 0;
    CHECK(r.next_chunk(&chunk) && r.get(&b) == AGES_OK && b == 7 && !r.next_chunk(&chunk));
    r.rewind();
    CHECK(r.next_chunk(&chunk) && chunk.version == 2);

    CHECK(r.open(sink.bytes.data(), sink.bytes.size(), "other") == AGES_ERR_CORRUPT_DATA && !r.next_chunk(&chunk));
    CHECK(r.open(sink.bytes.data(), sink.bytes.size() - 8, "demo") == AGES_ERR_CORRUPT_DATA);
    for (uint32_t i = 0; i < sink.bytes.size(); ++i) {
        if (i >= 8 && i < 12) continue;    // schema: the plugin's to check
        sink.bytes[i] ^= 0x01;
        CHECK(r.open(sink.bytes.data(), sink.bytes.size(), "demo") == AGES_ERR_CORRUPT_DATA);
        sink.bytes[i] ^= 0x01;
    }

    ages::BlobWriter bad(host, "demo", 1);
    CHECK(!bad.write(values, 4) && finish(bad, sink) == AGES_ERR_STATE);  // outside a chunk
    ages::BlobWriter open_chunk(host, "demo", 1);
    CHECK(open_chunk.begin_chunk(1, 1) && finish(open_chunk, sink) == AGES_ERR_STATE);
}

void test_tags(const ages::Host& host)
{
    ages::TagTable t(host);
    // Child before parent in one call; 90 is never defined and acts as a root.
    const ages::TagDef defs[] = {{3, 2}, {2, 1}, {1, 0}, {4, 1}, {5, 90}};
    CHECK(t.define(defs, 5) == AGES_OK && t.size() == 5);
    CHECK(t.matches(3, 3) && t.matches(3, 2) && t.matches(3, 1) && !t.matches(3, 4) && !t.matches(1, 3));
    CHECK(t.matches(5, 90) && t.matches(77, 77) && !t.matches(77, 1) && !t.matches(3, 0));
    CHECK(t.parent(3) == 2 && t.parent(1) == 0 && t.parent(77) == 0);
    CHECK(t.define(defs, 5) == AGES_OK && t.size() == 5);  // repeating is fine

    const ages::TagDef cycle[] = {{10, 11}, {11, 12}, {12, 10}};
    CHECK(t.define(cycle, 3) == AGES_ERR_INVALID_ARG && !t.contains(10));
    const ages::TagDef through_existing[] = {{90, 5}};
    CHECK(t.define(through_existing, 1) == AGES_ERR_INVALID_ARG);
    const ages::TagDef self[] = {{9, 9}}, zero[] = {{0, 1}}, other[] = {{3, 1}};
    CHECK(t.define(self, 1) == AGES_ERR_INVALID_ARG && t.define(zero, 1) == AGES_ERR_INVALID_ARG);
    CHECK(t.define(other, 1) == AGES_ERR_INVALID_ARG && t.parent(3) == 2);

    Sink sink = {ages::Array<uint8_t>(host)};
    ages::BlobWriter w(host, "t", 1);
    CHECK(w.begin_chunk(1, 1) && t.save(w) && w.end_chunk() && finish(w, sink) == AGES_OK);
    ages::BlobReader r;
    ages_state_chunk chunk;
    ages::TagTable copy(host);
    CHECK(r.open(sink.bytes.data(), sink.bytes.size(), "t") == AGES_OK && r.next_chunk(&chunk));
    CHECK(copy.load(r) == AGES_OK && copy.size() == 5 && copy.matches(3, 1));
}

void test_rng()
{
    // The published xoshiro128** 1.1 sequence for state {1, 2, 3, 4}.
    const uint32_t expected[10] = {11520u, 0u, 5927040u, 70819200u, 2031721883u,
                                   1637235492u, 1287239034u, 3734860849u, 3729100597u, 4258142804u};
    ages::Rng r;
    r.s[0] = 1, r.s[1] = 2, r.s[2] = 3, r.s[3] = 4;
    for (uint32_t e : expected) CHECK(r.next() == e);
    ages::Rng a(42), b(42), c(43);
    const uint32_t first = a.next();
    CHECK(first == b.next() && first != c.next() && a.valid());
    for (int i = 0; i < 10000; ++i) {
        CHECK(a.next_below(7) < 7);
        const float f = a.next_float();
        CHECK(f >= 0.0f && f < 1.0f);
    }
    CHECK(a.next_below(0) == 0 && a.next_below(1) == 0);
}

uint64_t hash_float(uint64_t h, float f)
{
    uint8_t b[4];
    memcpy(b, &f, 4);
    for (uint8_t x : b) h = (h ^ x) * 1099511628211ull;
    return h;
}

void test_dmath()
{
    namespace dm = ages::dmath;
    uint64_t h = 14695981039346656037ull;
    ages::Rng rng(3);
    for (int i = 0; i < 200000; ++i) {
        const float x = (rng.next_float() - 0.5f) * (i % 2 ? 20.0f : 20000.0f);
        const float y = (rng.next_float() - 0.5f) * 20.0f;
        const float s = dm::sin(x), c = dm::cos(x), a = dm::atan2(y, x), q = dm::sqrt(fabsf(x));
        CHECK(fabs(double(s) - ::sin(double(x))) < 1.2e-7 && fabs(double(c) - ::cos(double(x))) < 1.2e-7);
        CHECK(fabs(double(a) - ::atan2(double(y), double(x))) < 2.4e-7);
        h = hash_float(hash_float(hash_float(hash_float(h, s), c), a), q);
    }
    // The same bits from every compiler and OS (checked here for GCC and clang).
    printf("dmath hash %016llx\n", (unsigned long long)h);
#ifdef AGES_DMATH_HASH
    CHECK(h == AGES_DMATH_HASH);
#endif
    CHECK(dm::atan2(0.0f, 0.0f) == 0.0f && dm::atan2(0.0f, -1.0f) == dm::kPi && dm::sin(0.0f) == 0.0f);
    const float inf = __builtin_inff();
    CHECK(isnan(dm::sin(inf)) && isnan(dm::atan2(__builtin_nanf(""), 1.0f)));
    CHECK(fabsf(dm::atan2(inf, inf) - dm::kPi / 4) < 1e-6f && dm::cos(1e30f) == dm::cos(1e30f));

    const ages_vec3 x = dm::v3(1, 0, 0), y = dm::v3(0, 1, 0), z = dm::v3(0, 0, 1);
    CHECK(dm::distance(dm::cross(x, y), z) < 1e-6f && dm::dot(x, y) == 0.0f && dm::length(dm::normalize(dm::v3(3, 4, 0))) > 0.999f);
    const ages_quat q = dm::quat_axis_angle(z, dm::kPi / 2);
    CHECK(dm::distance(dm::quat_rotate(q, x), y) < 1e-6f);
    CHECK(dm::distance(dm::quat_rotate(dm::quat_mul(q, q), x), dm::v3(-1, 0, 0)) < 1e-6f);
    CHECK(dm::distance(dm::quat_rotate(dm::quat_conjugate(q), y), x) < 1e-6f);
    ages_transform parent = {}, child = {};
    parent.rot = q, parent.pos = dm::v3(10, 0, 0), parent.scale = dm::v3(2, 2, 2);
    child.rot = dm::quat_identity(), child.pos = dm::v3(1, 0, 0), child.scale = dm::v3(1, 1, 1);
    const ages_transform world = dm::transform_compose(parent, child);
    CHECK(dm::distance(world.pos, dm::v3(10, 2, 0)) < 1e-6f && world.scale.x == 2.0f);
}

// Every allocation failure leaves containers consistent and leak free.
void test_out_of_memory()
{
    for (long budget = 0; budget < 40; ++budget) {
        TestHost th;
        th.fail_after = budget;
        {
            const ages::Host host(&th.api);
            ages::HandlePool pool(host);
            ages::HashMap64 map(host);
            ages::TagTable tags(host);
            ages::Array<uint64_t> ids(host);
            for (uint32_t i = 0; i < 100; ++i) {
                const uint64_t id = pool.alloc();
                if (id) CHECK(pool.valid(id));
                map.set(i, i);
                const ages::TagDef def = {i + 1, 0};
                tags.define(&def, 1);
                ids.push(id);
            }
            CHECK(pool.size() <= 100 && map.size() <= 100 && tags.size() <= 100);
            for (uint32_t i = 0; i < pool.size(); ++i) CHECK(pool.valid(pool.id_at(i)));
            ages::BlobWriter w(host, "t", 1);
            Sink sink = {ages::Array<uint8_t>(host)};
            w.begin_chunk(1, 1);
            pool.save(w);
            w.end_chunk();
            const ages_result res = finish(w, sink);
            CHECK(res == AGES_OK || res == AGES_ERR_OUT_OF_MEMORY);
        }
        CHECK(th.live == 0);
    }
}

}  // namespace

int main()
{
    TestHost th;
    {
        const ages::Host host(&th.api);
        test_array(host);
        test_handle_pool(host);
        test_hash_map(host);
        test_crc32();
        test_blob(host);
        test_tags(host);
    }
    CHECK(th.live == 0);
    test_rng();
    test_dmath();
    test_out_of_memory();
    puts("core: all tests passed");
    return 0;
}
