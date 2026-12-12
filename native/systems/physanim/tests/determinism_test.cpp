// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Same inputs give the same bytes: one pre/post call over N instances equals N
// calls over one, and a context restored from a state blob carries on like the
// original. No solver: body states are made up.
#include <string.h>

#include "physanim_rig.hpp"

using namespace rig;

namespace {

constexpr uint32_t kInstances = 8, kBones = 5, kControls = 4;
constexpr uint32_t kCommands = kBones * AGES_PHYSANIM_COMMANDS_PER_BODY;

struct Outputs {
    ages_phys_body_cmd cmds[kInstances][kCommands];
    ages_phys_joint_target targets[kInstances][kControls];
    ages_physanim_joint_update updates[kInstances][kControls];
    ages_transform pose[kInstances][kBones];
    uint32_t counts[kInstances][3];
};

struct Side {
    test::Host host;
    const ages_plugin_desc* desc = nullptr;
    const ages_physanim_api* api = nullptr;
    ages_plugin_ctx* ctx = nullptr;
    ages_physanim_instance inst[kInstances] = {};

    Side(const Chain& chain, bool spawn) : host(test::space_unity())
    {
        desc = ages_plugin_get(AGES_ABI_MAJOR);
        CHECK(desc);
        api = static_cast<const ages_physanim_api*>(desc->api);
        CHECK_OK(desc->init(host.get(), &ctx));
        register_chain(api, ctx, 1, chain);
        if (!spawn) return;
        for (uint32_t n = 0; n < kInstances; ++n) {
            // Half in the world, half in component space.
            inst[n] = create(api, ctx, 1, n % 2 ? AGES_PHYSANIM_SPACE_COMPONENT : AGES_PHYSANIM_SPACE_WORLD);
            ages_phys_body bodies[kBones];
            ages_phys_joint joints[2 * kControls];
            for (uint32_t i = 0; i < kBones; ++i) bodies[i].id = (uint64_t(1) << 32) | (n * 16 + i + 1);
            for (uint32_t i = 0; i < 2 * kControls; ++i) joints[i].id = (uint64_t(1) << 32) | (n * 16 + i + 1);
            CHECK_OK(api->instance_bind_bodies(ctx, inst[n], bodies, kBones));
            CHECK_OK(api->instance_bind_joints(ctx, inst[n], joints, 2 * kControls));
        }
    }
    ~Side()
    {
        desc->shutdown(ctx);
        CHECK(host.live.load() == 0);
    }

    void frame(const Chain& chain, int f, bool split, Outputs* out)
    {
        static ages_transform pose[kInstances][kBones];
        static ages_phys_body_state states[kInstances][kBones];
        ages_physanim_pre_item pre[kInstances] = {};
        ages_physanim_post_item post[kInstances] = {};
        memset(out, 0, sizeof(*out));
        for (uint32_t n = 0; n < kInstances; ++n) {
            const float sway = 0.01f * float(f) * float(n + 1);
            for (uint32_t i = 0; i < kBones; ++i) {
                pose[n][i] = chain.ref[i];
                pose[n][i].pos.x += sway * float(i);
                memset(&states[n][i], 0, sizeof(states[n][i]));
                states[n][i].transform = chain.ref[i];
                states[n][i].transform.pos.z += 0.5f * sway;
            }
            pre[n].instance = inst[n];
            pre[n].dt = 1.0f / 60.0f;
            pre[n].component = xform(v3(sway * sway, 0, 0));
            pre[n].gravity = v3(0, -9.81f, 0);
            pre[n].pose_model = pose[n];
            pre[n].body_states = states[n];
            pre[n].out_commands = out->cmds[n];
            pre[n].out_targets = out->targets[n];
            pre[n].out_joint_updates = out->updates[n];
            pre[n].command_capacity = kCommands;
            pre[n].target_capacity = pre[n].joint_update_capacity = kControls;
            post[n].instance = inst[n];
            post[n].alpha = 0.5f;
            post[n].component = pre[n].component;
            post[n].pose_model = pose[n];
            post[n].body_states = states[n];
            post[n].prev_body_states = states[n];
            post[n].out_pose_model = out->pose[n];
        }
        if (split) {
            for (uint32_t n = 0; n < kInstances; ++n) CHECK_OK(api->pre_range(ctx, pre, n, n + 1));
            for (uint32_t n = kInstances; n-- > 0;) CHECK_OK(api->post_range(ctx, post, n, n + 1));
        } else {
            CHECK_OK(api->pre_range(ctx, pre, 0, kInstances));
            CHECK_OK(api->post_range(ctx, post, 0, kInstances));
        }
        for (uint32_t n = 0; n < kInstances; ++n) {
            out->counts[n][0] = pre[n].command_count;
            out->counts[n][1] = pre[n].target_count;
            out->counts[n][2] = pre[n].joint_update_count;
        }
    }
};

}  // namespace

int main()
{
    Chain chain(test::space_unity(), kBones, 3.0f);
    chain.add_joints();
    for (int32_t i = 1; i < int32_t(kBones); ++i) chain.add_control(i - 1, i, 2.0f, 8.0f);

    static Outputs a, b, c;
    Side whole(chain, true), split(chain, true);
    for (int f = 0; f < 30; ++f) {
        whole.frame(chain, f, false, &a);
        split.frame(chain, f, true, &b);
        CHECK(memcmp(&a, &b, sizeof(a)) == 0);
    }

    test::Blob state;
    CHECK_OK(whole.desc->state_save(whole.ctx, &state.writer));
    Side restored(chain, false);
    CHECK_OK(restored.desc->state_load(restored.ctx, state.data, state.size));
    memcpy(restored.inst, whole.inst, sizeof(restored.inst));  // ids survive a load
    for (int f = 30; f < 40; ++f) {
        whole.frame(chain, f, false, &a);
        restored.frame(chain, f, false, &c);
        CHECK(memcmp(&a, &c, sizeof(a)) == 0);
    }
    printf("AGES-PASS physanim determinism\n");
    return 0;
}
