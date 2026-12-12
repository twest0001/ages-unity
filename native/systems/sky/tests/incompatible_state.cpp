// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A hot swap to a build whose state format is incompatible is refused cleanly:
// state_load answers AGES_ERR_VERSION (or AGES_ERR_CORRUPT_DATA for a damaged
// blob), the receiving context stays valid and empty, and the running context
// that wrote the blob keeps running unchanged. The loader turns that refusal
// into a rolled-back swap (stage LOAD_STATE) and keeps the old image; its
// preflight refuses a build whose [state_schema_min, state_schema] does not
// contain the running schema before anything is loaded (tests/loader).
#include "sky_test.hpp"

namespace {

using test::Bytes;

void reseal(Bytes& blob)
{
    ages_state_header h;
    memcpy(&h, blob.data(), sizeof(h));
    h.total_size = blob.size();
    h.crc32 = ages::crc32(blob.data() + sizeof(h), blob.size() - sizeof(h));
    memcpy(blob.data(), &h, sizeof(h));
}

Bytes with_schema(Bytes blob, uint32_t schema)
{
    ages_state_header h;
    memcpy(&h, blob.data(), sizeof(h));
    h.schema = schema;
    memcpy(blob.data(), &h, sizeof(h));
    reseal(blob);
    return blob;
}

Bytes with_system(Bytes blob, const char* name)
{
    ages_state_header h;
    memcpy(&h, blob.data(), sizeof(h));
    memset(h.system, 0, sizeof(h.system));
    memcpy(h.system, name, strlen(name));
    memcpy(blob.data(), &h, sizeof(h));
    reseal(blob);
    return blob;
}

Bytes with_first_chunk_version(Bytes blob, uint32_t version)
{
    if (blob.size() < sizeof(ages_state_header) + sizeof(ages_state_chunk)) return blob;
    unsigned char* at = &blob[sizeof(ages_state_header)];
    ages_state_chunk c;
    memcpy(&c, at, sizeof(c));
    c.version = version;
    memcpy(at, &c, sizeof(c));
    reseal(blob);
    return blob;
}

ages_sky_frame_input camera(const test::Host& host, uint32_t frame)
{
    return test::frame_input(host, {0.5 * frame, 0.0, 2.0}, {1, 0.2, 0.05}, frame);
}

// A freshly initialised plugin (the "new image" of a swap) refuses `blob` and is
// left valid and empty: a good blob still loads into it afterwards.
void refused(const test::Fixture& running, const Bytes& blob, const Bytes& good, const char* what)
{
    ages_plugin_ctx* ctx = nullptr;
    CHECK(running.desc->init(&running.host.api, &ctx) == AGES_OK);
    const ages_result r = running.desc->state_load(ctx, blob.data(), blob.size());
    if (r != AGES_ERR_VERSION && r != AGES_ERR_CORRUPT_DATA)
        printf("  %s: state_load answered %d, want a version or corrupt-data refusal\n", what, int(r));
    CHECK(r == AGES_ERR_VERSION || r == AGES_ERR_CORRUPT_DATA);
    ages_sky_info info = {};
    info.size = sizeof(info);
    info.version = AGES_SKY_INFO_VERSION;
    CHECK(running.api->sky_info(ctx, running.sky, &info) != AGES_OK); // nothing half-loaded
    CHECK(running.desc->state_load(ctx, good.data(), good.size()) == AGES_OK);
    CHECK(running.api->sky_info(ctx, running.sky, &info) == AGES_OK);
    running.desc->shutdown(ctx);
}

void incompatible()
{
    test::Fixture fx;
    for (uint32_t frame = 0; frame < 8; ++frame) {
        test::Frame f;
        CHECK(f.build(fx, camera(fx.host, frame), fx.view) == AGES_OK);
    }
    CHECK(fx.desc->state_schema == AGES_SKY_STATE_SCHEMA);
    CHECK(fx.desc->state_schema_min <= fx.desc->state_schema);
    const Bytes good = test::save_state(fx.desc, fx.ctx);
    CHECK(good.size() > sizeof(ages_state_header) + sizeof(ages_state_chunk));
    if (good.size() <= sizeof(ages_state_header) + sizeof(ages_state_chunk)) return;

    // A build that writes a newer schema, or one older than state_schema_min.
    refused(fx, with_schema(good, AGES_SKY_STATE_SCHEMA + 1), good, "newer schema");
    refused(fx, with_schema(good, fx.desc->state_schema_min - 1), good, "older schema");
    // Another system's blob, and a chunk format this build does not know.
    refused(fx, with_system(good, "hsm"), good, "other system");
    refused(fx, with_first_chunk_version(good, 2), good, "newer chunk version");

    // The running context is untouched: it saves the same bytes and keeps
    // building the same frames as a copy restored from the good blob.
    CHECK(test::save_state(fx.desc, fx.ctx) == good);
    test::Fixture copy;
    copy.desc->shutdown(copy.ctx);
    copy.ctx = nullptr;
    CHECK(copy.desc->init(&copy.host.api, &copy.ctx) == AGES_OK);
    CHECK(copy.desc->state_load(copy.ctx, good.data(), good.size()) == AGES_OK);
    for (uint32_t frame = 8; frame < 12; ++frame) {
        test::Frame a, b;
        CHECK(a.build(fx, camera(fx.host, frame), fx.view) == AGES_OK);
        CHECK(b.build(copy, camera(copy.host, frame), fx.view) == AGES_OK);
        CHECK(memcmp(&a.constants, &b.constants, sizeof(a.constants)) == 0);
    }
}

}  // namespace

int main()
{
    test::section("sky incompatible state is refused, old state kept", incompatible);
    CHECK(test::g_live == 0);
    return test::done();
}
