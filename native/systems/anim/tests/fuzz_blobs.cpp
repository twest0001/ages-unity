// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// 100k damaged asset blobs through asset_register, then use of every one that is
// accepted. Hashes (ours and ACL's) are recomputed on most of them so the damage
// reaches the structural checks. Blobs are exact-size retained buffers, so the
// sanitizers see any read past the end.
#include "ages/animcore/asset_blob.hpp"
#include "ages/animcore/clip.hpp"
#include "anim_plugin_test.hpp"

using namespace anim_test;

namespace {

constexpr uint32_t kBones = 12;
constexpr ages_asset_id kSkel = 1, kUnderTest = 100;

struct Base {
    Blob blob;
    uint64_t acl_at = 0, acl_size = 0;
};

uint32_t rng = 12345;
uint32_t random_below(uint32_t n)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng % n;
}

void damage(uint8_t* bytes, uint64_t* size, const Base& base)
{
    const uint32_t edits = 1 + random_below(4);
    for (uint32_t k = 0; k < edits; ++k) {
        // Often aim at the headers: ours, or ACL's.
        uint64_t at;
        const uint32_t where = random_below(4);
        if (where == 0) at = 32 + random_below(96);
        else if (where == 1 && base.acl_size) at = base.acl_at + random_below(160);
        else if (where == 2 && base.acl_size) at = base.acl_at + random_below(uint32_t(base.acl_size));
        else at = random_below(uint32_t(*size));
        if (at + 4 > *size) at = *size - 4;
        switch (random_below(5)) {
        case 0: bytes[at] ^= uint8_t(1u << random_below(8)); break;
        case 1: bytes[at] = uint8_t(random_below(256)); break;
        case 2: memset(bytes + (at & ~uint64_t(3)), 0xFF, 4); break;
        case 3: {
            const uint32_t values[6] = {0, 1, 0x7FFFFFFFu, 0x80000000u, uint32_t(*size), uint32_t(*size) - 4};
            memcpy(bytes + (at & ~uint64_t(3)), &values[random_below(6)], 4);
            break;
        }
        default: {
            uint32_t v;
            memcpy(&v, bytes + (at & ~uint64_t(3)), 4);
            v += random_below(64) - 32;
            memcpy(bytes + (at & ~uint64_t(3)), &v, 4);
            break;
        }
        }
    }
    if (random_below(20) == 0) *size = 32 + random_below(uint32_t(*size - 31));
}

void fix_hashes(uint8_t* bytes, uint64_t size, const Base& base)
{
    if (base.acl_size && base.acl_at + base.acl_size <= size) {
        // raw_buffer_header {size, FNV-1a-32 of the rest}
        uint32_t h = 2166136261u;
        for (uint64_t i = base.acl_at + 8; i < base.acl_at + base.acl_size; ++i) h = (h ^ bytes[i]) * 16777619u;
        memcpy(bytes + base.acl_at + 4, &h, 4);
    }
    ages_asset_header header;
    memcpy(&header, bytes, sizeof header);
    header.total_size = size;
    header.content_hash = fnv1a64(bytes + sizeof header, size - sizeof header);
    memcpy(bytes, &header, sizeof header);
}

}  // namespace

int main(int argc, char** argv)
{
    const int iterations = argc > 1 ? atoi(argv[1]) : 100000;
    Plugin p(space_y_up_lh_m());
    const ProceduralSkeleton ps(kBones);
    const Space space(space_y_up_lh_m());
    static Base bases[5];
    p.skeleton(kSkel, ps.desc(), &bases[0].blob);
    float weights[kBones] = {1.0f, 0.5f};
    const ages_writer mw = bases[1].blob.writer();
    CHECK(p.api->mask_cook(p.ctx, kSkel, weights, kBones, &mw) == AGES_OK);
    const ages_clip_event events[3] = {make_event(AGES_CLIP_EVENT_SYNC, 0.0f, 0.0f, "left"),
                                       make_event(AGES_CLIP_EVENT_WINDOW, 0.1f, 0.4f, "window"),
                                       make_event(AGES_CLIP_EVENT_MARKER, 0.5f, 0.5f, "step")};
    // Raw, a one-segment ACL clip and a many-segment ACL clip.
    const uint32_t frames[3] = {20, 9, 200};
    for (int c = 0; c < 3; ++c) {
        const ProceduralClip clip(ps, frames[c], 30.0f, space);
        ages_clip_desc d = clip.desc();
        d.events = events;
        d.event_count = 3;
        if (d.frame_count < 20) d.event_count = 1;
        d.compression = c == 0 ? AGES_CLIP_COMPRESS_RAW : AGES_CLIP_COMPRESS_ACL;
        Base& base = bases[2 + c];
        const ages_writer w = base.blob.writer();
        CHECK(p.api->clip_cook(p.ctx, kSkel, &d, &w) == AGES_OK);
        ClipView view;
        CHECK(clip_open(base.blob.data, base.blob.size, &view) == AGES_OK);
        if (view.acl_tracks) {
            base.acl_at = uint64_t(static_cast<const uint8_t*>(view.acl_tracks) - base.blob.data);
            memcpy(&base.acl_size, base.blob.data + base.acl_at, 4);
        }
    }

    static ages_transform pose[AGES_ANIM_MAX_BONES], model[AGES_ANIM_MAX_BONES];
    static float curves[AGES_ANIM_MAX_CURVES];
    static ages_clip_event copied[64];
    uint32_t accepted[5] = {};
    for (int i = 0; i < iterations; ++i) {
        const uint32_t which = random_below(5);
        const Base& base = bases[which];
        uint64_t size = base.blob.size;
        uint8_t* bytes = static_cast<uint8_t*>(malloc(size_t(size)));
        memcpy(bytes, base.blob.data, size_t(size));
        damage(bytes, &size, base);
        if (random_below(10)) fix_hashes(bytes, size, base);
        if (size < base.blob.size) {  // exact-size buffer for the truncated blob
            uint8_t* exact = static_cast<uint8_t*>(malloc(size_t(size)));
            memcpy(exact, bytes, size_t(size));
            free(bytes);
            bytes = exact;
        }
        const ages_result r = p.api->asset_register(p.ctx, kUnderTest, bytes, size, AGES_ASSET_REG_RETAIN);
        if (r >= 0) {
            ++accepted[which];
            if (which == 0) {
                ages_skeleton_info info = {sizeof info, AGES_SKELETON_INFO_VERSION, 0, 0, 0};
                CHECK(p.api->skeleton_info(p.ctx, kUnderTest, &info) == AGES_OK);
                CHECK(p.api->skeleton_get(p.ctx, kUnderTest, nullptr, pose, AGES_ANIM_MAX_BONES) == AGES_OK);
                char name[300];
                for (uint32_t b = 0; b < info.bone_count; ++b)
                    CHECK(p.api->skeleton_bone_name(p.ctx, kUnderTest, b, name, sizeof name) == AGES_OK);
                CHECK(p.api->local_to_model(p.ctx, kUnderTest, pose, model) == AGES_OK);
            } else if (which == 1) {
                p.api->blend_poses(p.ctx, kSkel, pose, model, 0.5f, kUnderTest, pose);
            } else {
                ages_clip_info info = {};
                info.size = sizeof info;
                info.version = AGES_CLIP_INFO_VERSION;
                CHECK(p.api->clip_info(p.ctx, kUnderTest, &info) == AGES_OK);
                CHECK(info.track_count == kBones);
                uint32_t n = 0;
                p.api->clip_events(p.ctx, kUnderTest, copied, 64, &n);
                const float times[5] = {0.0f, info.duration, info.duration * 0.5f, info.duration * 0.997f,
                                        info.duration * float(random_below(1000)) / 1000.0f};
                for (const float t : times) {
                    const ages_anim_sample_job job = {kUnderTest, t, 0, pose, curves};
                    p.api->sample_range(p.ctx, &job, 0, 1, 0);
                }
                ages_transform delta;
                p.api->clip_root_motion(p.ctx, kUnderTest, info.duration * 0.7f, info.duration * 0.2f, &delta);
                const ages_anim_player player = p.player(kSkel, 1);
                p.play(player, kUnderTest, 0.0f, 0, 0, 3.0f);
                Frame f(&player, 1, kBones, 0, 4);
                f.run(p, 0.4f);
                f.run(p, 0.4f);
                CHECK(p.api->player_destroy(p.ctx, player) == AGES_OK);
            }
            CHECK(p.api->asset_unregister(p.ctx, kUnderTest) == AGES_OK);
        } else {
            CHECK(r == AGES_ERR_CORRUPT_DATA || r == AGES_ERR_VERSION || r == AGES_ERR_NOT_FOUND);
        }
        free(bytes);
    }
    printf("  fuzz: %d blobs, accepted skeleton %u mask %u clips %u/%u/%u\n", iterations, accepted[0], accepted[1],
           accepted[2], accepted[3], accepted[4]);
    puts("anim fuzz_blobs: OK");
    return 0;
}
