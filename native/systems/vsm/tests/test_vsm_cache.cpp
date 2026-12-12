// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cache entries: ids and next data over a scripted sequence, ageing of
// unreferenced entries, cache keys, drops and resource generations.
#include <map>
#include <tuple>

#include "tests/vsm_test.hpp"

using namespace test;

namespace {

// (light slot, packed view id; local lights are shared so theirs is 0)
typedef std::pair<int32_t, int32_t> Key;
struct Maps {
    int32_t base;
    uint32_t count;
};

// Groups the records by the entry they belong to: maps of an entry have
// consecutive ids.
std::map<Key, Maps> entries_of(const FrameOut& o)
{
    std::vector<std::pair<uint32_t, const Record*>> sorted;
    for (size_t i = 0; i < o.ids.size(); ++i) sorted.push_back({o.ids[i], &o.records[i]});
    std::map<uint32_t, const Record*> by_id(sorted.begin(), sorted.end());
    CHECK(by_id.size() == o.ids.size());  // no id twice
    std::map<Key, Maps> out;
    for (const auto& r : by_id) {
        const bool local = r.second->i(kRecLightType) != AGES_VSM_LIGHT_DIRECTIONAL;
        const Key key{r.second->i(kRecLightId), local ? 0 : r.second->i(kRecViewId)};
        auto it = out.find(key);
        if (it == out.end()) {
            out[key] = Maps{static_cast<int32_t>(r.first), 1};
        } else {
            CHECK(r.first == uint32_t(it->second.base) + it->second.count);
            ++it->second.count;
        }
    }
    return out;
}

// Every entry alive in both frames is mapped one to one; nothing else is kept.
void check_next(const std::map<Key, Maps>& before, const std::map<Key, Maps>& now, const FrameOut& o)
{
    std::vector<int> used(o.next.size(), 0);
    for (const auto& e : before) {
        const auto it = now.find(e.first);
        if (it == now.end()) continue;
        CHECK(it->second.count == e.second.count);
        for (uint32_t m = 0; m < e.second.count; ++m) {
            const size_t prev = size_t(e.second.base) + m;
            CHECK(prev < o.next.size());
            if (prev >= o.next.size()) continue;
            CHECK(o.next[prev].flags & AGES_VSM_NEXT_ID_VALID);
            CHECK(o.next[prev].next_id == it->second.base + int32_t(m));
            used[prev] = 1;
        }
    }
    for (size_t i = 0; i < o.next.size(); ++i)
        if (!used[i]) CHECK(o.next[i].flags == 0);
}

void scripted_sequence()
{
    Vsm vsm;
    vsm.levels(0, 3);
    const ages_vsm_view views[2] = {vsm.view(camera(0, 0, 2)), vsm.view(camera(5, 1, 2, 1.0f))};
    const ages_vsm_light sun = vsm.light(directional(0.3f, 0.2f, -1));
    std::vector<ages_vsm_light> locals;
    locals.push_back(vsm.light(spot_light(3, 0, 4, 12)));
    locals.push_back(vsm.light(point_light(6, 2, 3, 8)));

    std::map<Key, Maps> before;
    std::map<Key, uint32_t> last_seen;
    Random rng(7);
    for (int f = 1; f <= 100; ++f) {
        if (f % 7 == 0 && locals.size() < 6) {
            const float x = rng.range(-5, 15), y = rng.range(-8, 8);
            locals.push_back(vsm.light(rng.below(2) ? spot_light(x, y, 3, 10) : point_light(x, y, 3, 6)));
        }
        if (f % 11 == 0 && !locals.empty()) {
            const uint32_t at = rng.below(static_cast<uint32_t>(locals.size()));
            CHECK_OK(vsm.api->light_destroy(vsm.ctx, locals[at]));
            locals.erase(locals.begin() + at);
        }
        // Views alternate; some frames leave a local light out for a while.
        const ages_vsm_view view = views[f % 2];
        std::vector<ages_vsm_view_light> pairs = {{view, sun}};
        for (size_t i = 0; i < locals.size(); ++i)
            if ((f / 5 + i) % 4 != 0) pairs.push_back({view, locals[i]});
        const FrameOut o = vsm.frame(pairs);

        CHECK(o.bindings.size() == pairs.size());
        const std::map<Key, Maps> now = entries_of(o);
        if (f > 1) check_next(before, now, o);
        for (const ages_vsm_light_binding& b : o.bindings) {
            CHECK(b.vsm_id >= 0);
            const bool directional_light = (b.flags & AGES_VSM_BINDING_DIRECTIONAL) != 0;
            const Record* r = vsm.record(o, b.vsm_id);
            CHECK(r != nullptr);
            if (!r) continue;
            CHECK(((r->i(kRecFlags) & (1 << 2)) == 0));  // referenced
            CHECK(directional_light == (r->i(kRecLightType) == AGES_VSM_LIGHT_DIRECTIONAL));
            last_seen[Key{r->i(kRecLightId), directional_light ? r->i(kRecViewId) : 0}] = f;
        }
        // An entry nobody asks for stays max_light_age_frames (10), no longer.
        for (const auto& e : now) CHECK(f - last_seen[e.first] <= 10);
        before = now;
    }
}

void unreferenced_expiry()
{
    Vsm vsm;
    vsm.levels(0, 3);
    const ages_vsm_view view = vsm.view(camera(0, 0, 2));
    const ages_vsm_light sun = vsm.light(directional(0, 0, -1));
    const ages_vsm_light spot = vsm.light(spot_light(3, 0, 4, 12));
    for (int f = 0; f < 3; ++f) vsm.frame({{view, sun}, {view, spot}});
    CHECK(vsm.stats().cache_entry_count == 2);
    for (int age = 1; age <= 12; ++age) {
        const FrameOut o = vsm.frame({{view, sun}});
        const bool kept = age <= 10;
        CHECK(vsm.stats().cache_entry_count == (kept ? 2u : 1u));
        CHECK(vsm.stats().unreferenced_entry_count == (kept ? 1u : 0u));
        CHECK(o.info.projection_record_count == (kept ? 5u : 4u));
        if (kept) {
            // The light keeps a map, flagged unreferenced, with its pages.
            int32_t spot_id = -1;
            for (size_t i = 0; i < o.ids.size(); ++i)
                if (o.records[i].i(kRecLightType) == AGES_VSM_LIGHT_SPOT) {
                    spot_id = o.ids[i];
                    CHECK(o.records[i].i(kRecFlags) & (1 << 2));
                }
            CHECK(spot_id >= 8192);
        }
    }
}

// A key change renders one frame uncached, rebuilds cached, then keeps pages.
void cache_keys()
{
    Vsm vsm;
    vsm.levels(0, 3);
    const ages_vsm_view view = vsm.view(camera(0, 0, 2));
    const ages_vsm_light sun = vsm.light(directional(0.2f, 0, -1));
    const ages_vsm_light spot = vsm.light(spot_light(3, 0, 4, 12));
    const std::vector<ages_vsm_view_light> pairs = {{view, sun}, {view, spot}};
    FrameOut o;
    auto uncached = [&](int pair) { return (o.bindings[pair].flags & AGES_VSM_BINDING_UNCACHED) != 0; };
    auto keeps = [&](int pair) {
        // next data is indexed by last frame's id, which did not change here.
        const int32_t id = o.bindings[pair].vsm_id;
        return id < int32_t(o.next.size()) && (o.next[id].flags & AGES_VSM_NEXT_KEEP_PAGE) != 0;
    };
    o = vsm.frame(pairs);
    CHECK(uncached(0) && uncached(1));
    o = vsm.frame(pairs);
    CHECK(!uncached(0) && !uncached(1) && !keeps(0) && !keeps(1));
    for (int i = 0; i < 3; ++i) {
        o = vsm.frame(pairs);
        CHECK(!uncached(0) && !uncached(1) && keeps(0) && keeps(1));
    }
    ages_vsm_light_desc d = spot_light(3.5, 0, 4, 12);
    CHECK_OK(vsm.api->light_update(vsm.ctx, spot, &d));
    o = vsm.frame(pairs);
    CHECK(uncached(1) && !keeps(1) && keeps(0));
    o = vsm.frame(pairs);
    o = vsm.frame(pairs);
    CHECK(!uncached(1) && keeps(1));

    d = directional(0.25f, 0, -1);
    CHECK_OK(vsm.api->light_update(vsm.ctx, sun, &d));
    o = vsm.frame(pairs);
    CHECK(uncached(0) && !keeps(0) && keeps(1));
    for (int i = 0; i < 3; ++i) o = vsm.frame(pairs);
    CHECK(keeps(0) && keeps(1));

    // Dropping everything, caching off, and the per-light flag.
    CHECK_OK(vsm.api->invalidate_all(vsm.ctx));
    o = vsm.frame(pairs);
    CHECK(!(o.info.flags & AGES_VSM_INFO_PREV_GPU_DATA) && uncached(0) && uncached(1));
    for (int i = 0; i < 3; ++i) o = vsm.frame(pairs);
    o = vsm.frame(pairs, 0, AGES_VSM_FRAME_DROP_ALL);
    CHECK(!(o.info.flags & AGES_VSM_INFO_PREV_GPU_DATA) && uncached(0) && !keeps(0));
    for (int i = 0; i < 3; ++i) o = vsm.frame(pairs);
    CHECK(keeps(0) && (o.info.flags & AGES_VSM_INFO_PREV_GPU_DATA));
    o = vsm.frame(pairs, 0, AGES_VSM_FRAME_CACHE_DISABLED);
    CHECK(uncached(0) && uncached(1) && !keeps(0));
    o = vsm.frame(pairs, 0, AGES_VSM_FRAME_CACHE_DISABLED);
    CHECK(uncached(0) && uncached(1));

    for (int i = 0; i < 4; ++i) o = vsm.frame(pairs);
    d.flags = AGES_VSM_LIGHT_FORCE_INVALIDATE;
    CHECK_OK(vsm.api->light_update(vsm.ctx, sun, &d));
    for (int i = 0; i < 3; ++i) {
        o = vsm.frame(pairs);
        CHECK(uncached(0) && !keeps(0) && keeps(1));
    }
}

void views_and_lights()
{
    Vsm vsm;
    vsm.levels(0, 3);
    const ages_vsm_view a = vsm.view(camera(0, 0, 2));
    const ages_vsm_view b = vsm.view(camera(2, 0, 2, 0.5f));
    ages_vsm_view_desc t = camera(1, 0, 2);
    t.flags = AGES_VSM_VIEW_TRANSIENT;
    const ages_vsm_view preview = vsm.view(t);
    const ages_vsm_light sun = vsm.light(directional(0, 0, -1));
    const ages_vsm_light bulb = vsm.light(point_light(3, 0, 4, 12));

    // Two cameras: a clipmap each, one cube map shared. A repeated pair shares.
    FrameOut o = vsm.frame({{a, sun}, {b, sun}, {a, bulb}, {b, bulb}, {a, sun}});
    CHECK(o.bindings.size() == 5);
    CHECK(o.bindings[0].vsm_id != o.bindings[1].vsm_id);
    CHECK(o.bindings[2].vsm_id == o.bindings[3].vsm_id && o.bindings[2].map_count == 6);
    CHECK(o.bindings[0].vsm_id == o.bindings[4].vsm_id &&
          o.bindings[0].first_raster_view == o.bindings[4].first_raster_view);
    CHECK(o.info.num_full_shadow_maps == 4 + 4 + 6 && o.info.num_single_page_shadow_maps == 0);
    CHECK(o.views.size() == 4 + 4 + 6 * AGES_VSM_MAX_MIP_LEVELS);

    // A transient view is never cached and leaves nothing behind.
    for (int i = 0; i < 4; ++i) o = vsm.frame({{preview, sun}});
    CHECK(o.bindings[0].flags & AGES_VSM_BINDING_UNCACHED);
    o = vsm.frame({});
    CHECK(vsm.stats().cache_entry_count == 3);  // a, b, bulb; none for the preview

    // Destroying a view or a light drops its entries at once.
    CHECK_OK(vsm.api->view_destroy(vsm.ctx, b));
    CHECK(vsm.stats().cache_entry_count == 2);
    CHECK_OK(vsm.api->light_destroy(vsm.ctx, bulb));
    CHECK(vsm.stats().cache_entry_count == 1);
    ages_vsm_view_light stale = {b, sun};
    ages_vsm_frame_desc f = {sizeof f, AGES_VSM_FRAME_DESC_VERSION, 99, 0, &stale, 1, 0};
    ages_vsm_frame_info info;
    CHECK(vsm.api->begin_frame(vsm.ctx, &f, &info) == AGES_ERR_INVALID_HANDLE);

    // Far lights fall back to single-page maps and are refreshed in turn.
    const ages_vsm_light far1 = vsm.light(spot_light(4000, 0, 4, 3));
    const ages_vsm_light far2 = vsm.light(spot_light(4000, 50, 4, 3));
    std::vector<ages_vsm_view_light> pairs = {{a, far1}, {a, far2}};
    int rendered[2] = {0, 0};
    for (int i = 0; i < 12; ++i) {
        o = vsm.frame(pairs);
        for (int k = 0; k < 2; ++k) {
            CHECK(o.bindings[k].flags & AGES_VSM_BINDING_DISTANT);
            CHECK(o.bindings[k].vsm_id >= 0 && o.bindings[k].vsm_id < 8192);
            if (i >= 4 && (o.bindings[k].flags & AGES_VSM_BINDING_RENDER)) ++rendered[k];
        }
        CHECK(o.info.num_single_page_shadow_maps == 2);
    }
    // At most one refresh per frame, shared fairly.
    CHECK(rendered[0] + rendered[1] <= 8 && rendered[0] >= 3 && rendered[1] >= 3);
}

void resources()
{
    Vsm vsm;
    ages_vsm_resource_desc r;
    CHECK_OK(vsm.api->get_resource_desc(vsm.ctx, &r));
    CHECK(r.pool_width == 16384 && r.pool_height == 2048 && r.pool_slices == 2 && r.max_physical_pages == 2048);
    CHECK(r.page_table_width == 64 * 128 && r.page_table_height == 192 && r.hzb_width == 0);
    CHECK(r.page_list_ints == 4 * 2049 && r.dirty_flag_words == 2048 * 6 + 1);
    CHECK(r.projection_buffer_bytes == (8192 + 64) * 368 && r.gpu_format == AGES_VSM_GPU_FORMAT);
    int64_t v = 0;
    CHECK_OK(vsm.desc->query(vsm.ctx, "max_full_shadow_maps", &v));
    CHECK(v == 64 * 42 - 1);

    const ages_vsm_view view = vsm.view(camera(0, 0, 2));
    std::vector<ages_vsm_view_light> pairs = {{view, vsm.light(directional(0, 0, -1))}};
    FrameOut o = vsm.frame(pairs);
    CHECK(o.info.flags & AGES_VSM_INFO_RESOURCES_CHANGED);
    CHECK_OK(vsm.api->get_resource_desc(vsm.ctx, &r));
    const uint32_t generation = r.generation;
    for (int i = 0; i < 3; ++i) o = vsm.frame(pairs);
    CHECK(!(o.info.flags & AGES_VSM_INFO_RESOURCES_CHANGED));

    // More maps than one page-table row: a new generation, the cache survives.
    for (int i = 0; i < 20; ++i) pairs.push_back({view, vsm.light(point_light(i, 0, 3, 5))});
    o = vsm.frame(pairs);
    CHECK(o.info.flags & AGES_VSM_INFO_RESOURCES_CHANGED);
    CHECK(o.info.flags & AGES_VSM_INFO_PREV_GPU_DATA);
    CHECK_OK(vsm.api->get_resource_desc(vsm.ctx, &r));
    CHECK(r.generation == generation + 1 && r.page_table_height == 3 * 192 && !(r.flags & AGES_VSM_RES_DROP_GPU_CACHE));

    // A smaller pool loses the cache.
    ages_vsm_config c = vsm.config();
    c.max_physical_pages = 512;
    vsm.configure(c);
    CHECK_OK(vsm.api->get_resource_desc(vsm.ctx, &r));
    CHECK(r.generation == generation + 2 && r.pool_height == 512 && (r.flags & AGES_VSM_RES_DROP_GPU_CACHE));
    o = vsm.frame(pairs);
    CHECK(!(o.info.flags & AGES_VSM_INFO_PREV_GPU_DATA));
    CHECK(o.info.flags & AGES_VSM_INFO_RESOURCES_CHANGED);
}

}  // namespace

int main()
{
    section("cache ids and next data over 100 scripted frames", scripted_sequence);
    section("unreferenced entries expire after max_light_age_frames", unreferenced_expiry);
    section("cache-key changes, drops and forced invalidation", cache_keys);
    section("shared, transient, destroyed and distant lights", views_and_lights);
    section("resource sizes and generations", resources);
    return finish();
}
