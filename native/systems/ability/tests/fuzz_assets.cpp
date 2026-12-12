// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ABL-A-5: seeded mutations of every asset kind. A mutant is refused with a
// data error or accepted; accepted ones are linked and run. Run under the
// linux-debug preset for ASan and UBSan.
#include <map>

#include "systems/ability/tests/fuzz_support.hpp"

using namespace abt;

namespace {

constexpr uint32_t kMutations = 100000;

struct Seeds {
    std::map<int32_t, std::vector<Bytes>> by_kind;
    std::map<uint64_t, Bytes> by_id;
    static ages_result take(void* user, const void* data, uint64_t size)
    {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        static_cast<Seeds*>(user)->add(Bytes(p, p + size));
        return AGES_OK;
    }
    void add(const Bytes& blob)
    {
        ages_ab_asset_header h;
        memcpy(&h, blob.data(), sizeof h);
        by_kind[h.kind].push_back(blob);
        by_id[h.id] = blob;
    }
};

struct Target : Plugin {
    ages_ab_actor actors[4] = {};
    Seeds seeds;
    int accepted = 0, linked = 0, applied = 0;

    Target()
    {
        const Bytes dictionary = arena_dictionary();
        CHECK(ages_ab_arena_assets(dictionary.data(), dictionary.size(), Seeds::take, &seeds) == AGES_OK);
        seeds.add(cue_routes(0xA004, dictionary, "Cue", {tag_id("Cue.Burn")}));
        for (const auto& [id_, blob] : seeds.by_id) add(blob);
        CHECK(link() == AGES_OK);
        create_world(AGES_AB_WORLD_EVENTS_ALL_ATTRIBUTES | AGES_AB_WORLD_EVENTS_ALL_TAGS);
        for (ages_ab_actor& a : actors) a = actor(ARENA_ASSET_SCHEMA);
    }

    // Run the definitions: every effect once, some time, then clean up.
    void exercise(uint32_t turn)
    {
        for (uint64_t def = ARENA_FX_BURN; def <= ARENA_FX_STORM; ++def) {
            const ages_ab_effect_spec s = spec(def, actors[turn % 4], actors[(turn + def) % 4]);
            ages_ab_apply_result r = {};
            const ages_result res = api->effects_apply(ctx, world, &s, 1, &r);
            CHECK(res == AGES_OK || refusal(res));
            if (res == AGES_OK && r.result >= 0) ++applied;
        }
        CHECK(api->frame_step(ctx, world, 0.6f) == AGES_OK);
        CHECK(api->frame_step(ctx, world, 5.0f) == AGES_OK);
        for (const ages_ab_actor a : actors) {
            const ages_ab_effect_filter* all = nullptr;
            ages_ab_effect list[64];
            uint32_t n = 0;
            if (api->effects_list(ctx, world, a, all, list, 64, &n) < 0) continue;
            for (uint32_t i = 0; i < n && i < 64; ++i) {
                const ages_ab_effect_remove rm = {list[i], -1, 0};
                api->effects_remove(ctx, world, &rm, 1);
            }
        }
        const ages_ab_event* e = nullptr;
        uint64_t n = 0;
        CHECK(api->events_get(ctx, world, &e, &n) == AGES_OK);
        CHECK(api->events_consume(ctx, world, n) == AGES_OK);
    }

    void kind(int32_t k)
    {
        const std::vector<Bytes>& list = seeds.by_kind[k];
        CHECK(!list.empty());
        if (list.empty()) return;
        ages::Rng rng(uint64_t(k) * 7919);
        accepted = linked = applied = 0;
        const int failures = test::g_failures;
        for (uint32_t n = 0; n < kMutations; ++n) {
            const Bytes& seed = list[rng.next_below(uint32_t(list.size()))];
            Bytes mutant = mutate(seed, rng, 0, true);
            if (mutant.size() >= sizeof(ages_ab_asset_header) && rng.next_below(2)) {
                const uint64_t size = mutant.size();
                memcpy(&mutant[offsetof(ages_ab_asset_header, total_size)], &size, sizeof size);
            }
            const Bytes exact(mutant.begin(), mutant.end());  // so that ASan sees overreads
            const ages_result r = api->asset_register(ctx, exact.data(), exact.size());
            CHECK(r == AGES_OK || refusal(r));
            if (r != AGES_OK && !refusal(r)) printf("  asset_register returned %d\n", r);
            if (r != AGES_OK) continue;
            ++accepted;
            const ages_result l = api->assets_link(ctx, n % 2 ? AGES_AB_LINK_REFRESH_LIVE : 0u);
            CHECK(l == AGES_OK || refusal(l));
            if (l == AGES_OK) {
                ++linked;
                if (linked % 4 == 1) exercise(n);
            }
            // Put the original back, and whatever the mutant's id displaced.
            ages_ab_asset_header was, is;
            memcpy(&was, seed.data(), sizeof was);
            memcpy(&is, exact.data(), sizeof is);
            if (is.id != was.id) {
                const auto other = seeds.by_id.find(is.id);
                if (other != seeds.by_id.end()) add(other->second);
                else api->asset_unregister(ctx, is.id);
            }
            add(seed);
            const ages_result back = link();
            CHECK(back == AGES_OK);
            if (back != AGES_OK || test::g_failures != failures) {
                printf("  stopped at mutation %u of kind %d (link %d)\n", n, k, back);
                return;
            }
        }
        printf("  kind %d: %u mutants, %d accepted, %d linked, %d effects applied\n", k, kMutations, accepted, linked,
               applied);
        CHECK(accepted > 0 && applied > 0);
    }
};

}  // namespace

int main()
{
    test::g_quiet = true;
    {
        Target t;
        const struct {
            int32_t kind;
            const char* name;
        } kinds[] = {{AGES_AB_ASSET_TAGS, "ABL-A-5 fuzz tag dictionary"},
                     {AGES_AB_ASSET_SCHEMA, "ABL-A-5 fuzz schema"},
                     {AGES_AB_ASSET_CURVES, "ABL-A-5 fuzz curve table"},
                     {AGES_AB_ASSET_EFFECT, "ABL-A-5 fuzz effect"},
                     {AGES_AB_ASSET_ABILITY, "ABL-A-5 fuzz ability"},
                     {AGES_AB_ASSET_CALC, "ABL-A-5 fuzz calc program"},
                     {AGES_AB_ASSET_CUE_ROUTES, "ABL-A-5 fuzz cue routes"}};
        for (const auto& k : kinds) test::section(k.name, [&] { t.kind(k.kind); });
    }
    test::section("fuzz assets: no leaks", [] { CHECK(test::g_live.load() == 0); });
    return test::g_failures ? 1 : 0;
}
