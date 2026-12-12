// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Builds dialogue asset blobs for tests, and wraps one plugin context.
#pragma once

#include <map>
#include <vector>

#include "ages/ages_dialog.h"
#include "../../sobj/tests/test_host.hpp"

extern "C" const ages_plugin_desc* AGES_CALL ages_plugin_get(uint32_t host_abi_major);

namespace test {

struct Node {
    int32_t kind = AGES_DIALOG_NODE_LINE;
    uint32_t flags = 0;
    int32_t order = AGES_DIALOG_ORDER_FIRST;
    std::vector<uint32_t> links; // node ids
    std::vector<ages_dialog_requirement_def> reqs;
    std::vector<ages_dialog_effect_def> effects;
    std::vector<ages_dialog_choice_def> choices;
    uint32_t task_kind = 0;
    uint32_t link_entry_id = 0;
};

struct Entry {
    uint32_t entry_id;
    uint32_t identifier_id;
    std::vector<uint32_t> links; // node ids
};

struct AssetBuilder {
    std::map<uint32_t, Node> nodes; // by id: the blob wants ascending ids
    std::vector<ages_dialog_var_def> vars;
    std::vector<Entry> entries;

    Node& node(uint32_t id, int32_t kind = AGES_DIALOG_NODE_LINE)
    {
        Node& n = nodes[id];
        n.kind = kind;
        return n;
    }
    // A line reached by a player choice.
    Node& option(uint32_t id)
    {
        Node& n = node(id);
        n.choices.push_back({ 1000 + id, 0, AGES_DIALOG_NONE, 0 });
        return n;
    }
    uint32_t var(uint32_t name_id, int32_t def = 0)
    {
        vars.push_back({ name_id, AGES_DIALOG_TYPE_I32, uint32_t(def) });
        return uint32_t(vars.size() - 1);
    }
    void entry(uint32_t entry_id, std::vector<uint32_t> links, uint32_t identifier_id = 0)
    {
        entries.push_back({ entry_id, identifier_id, links });
    }

    Bytes build() const
    {
        std::map<uint32_t, uint32_t> index;
        uint32_t next = 0;
        for (const auto& kv : nodes)
            index[kv.first] = next++;

        std::vector<ages_dialog_node_def> node_defs;
        std::vector<uint32_t> links;
        std::vector<ages_dialog_requirement_def> reqs;
        std::vector<ages_dialog_effect_def> effects;
        std::vector<ages_dialog_choice_def> choices;
        std::vector<ages_dialog_entry_def> entry_defs;

        for (const auto& kv : nodes) {
            const Node& n = kv.second;
            ages_dialog_node_def d = {};
            d.id = kv.first;
            d.kind = n.kind;
            d.flags = n.flags;
            d.branch_order = n.order;
            d.link_begin = uint32_t(links.size());
            d.link_count = uint32_t(n.links.size());
            for (uint32_t to : n.links)
                links.push_back(index.at(to));
            d.requirement_begin = uint32_t(reqs.size());
            d.requirement_count = uint32_t(n.reqs.size());
            reqs.insert(reqs.end(), n.reqs.begin(), n.reqs.end());
            d.effect_begin = uint32_t(effects.size());
            d.effect_count = uint32_t(n.effects.size());
            effects.insert(effects.end(), n.effects.begin(), n.effects.end());
            d.choice_begin = uint32_t(choices.size());
            d.choice_count = uint32_t(n.choices.size());
            choices.insert(choices.end(), n.choices.begin(), n.choices.end());
            d.speaker_id = 7;
            d.text_id = 100 + kv.first;
            d.task_kind = n.task_kind;
            d.link_entry_id = n.link_entry_id;
            node_defs.push_back(d);
        }
        for (const Entry& e : entries) {
            entry_defs.push_back({ e.entry_id, e.identifier_id, uint32_t(links.size()), uint32_t(e.links.size()) });
            for (uint32_t to : e.links)
                links.push_back(index.at(to));
        }

        ages_dialog_asset_header h = {};
        h.magic = AGES_DIALOG_ASSET_MAGIC;
        h.version = AGES_DIALOG_ASSET_VERSION;
        h.header_size = sizeof(h);
        h.node_count = uint32_t(node_defs.size());
        h.link_count = uint32_t(links.size());
        h.requirement_count = uint32_t(reqs.size());
        h.effect_count = uint32_t(effects.size());
        h.choice_count = uint32_t(choices.size());
        h.var_count = uint32_t(vars.size());
        h.entry_count = uint32_t(entry_defs.size());

        Bytes out(sizeof(h));
        const auto append = [&out](const void* p, size_t n) {
            const uint8_t* b = static_cast<const uint8_t*>(p);
            out.insert(out.end(), b, b + n);
        };
        append(node_defs.data(), node_defs.size() * sizeof(node_defs[0]));
        append(links.data(), links.size() * sizeof(uint32_t));
        append(reqs.data(), reqs.size() * sizeof(ages_dialog_requirement_def));
        append(effects.data(), effects.size() * sizeof(ages_dialog_effect_def));
        append(choices.data(), choices.size() * sizeof(ages_dialog_choice_def));
        append(vars.data(), vars.size() * sizeof(ages_dialog_var_def));
        append(entry_defs.data(), entry_defs.size() * sizeof(ages_dialog_entry_def));
        h.total_size = uint32_t(out.size());
        memcpy(out.data(), &h, sizeof(h));
        return out;
    }
};

typedef std::vector<ages_dialog_cmd> Cmds;

struct Ctx {
    const ages_plugin_desc* desc = ages_plugin_get(AGES_ABI_MAJOR);
    const ages_dialog_api* api = static_cast<const ages_dialog_api*>(desc->api);
    ages_plugin_ctx* ctx = nullptr;
    ages_dialog_cmd buffer[AGES_DIALOG_MAX_CMDS];
    uint32_t count = 0;
    ages_result last = AGES_OK;

    Ctx() { CHECK(desc->init(host(), &ctx) == AGES_OK); }
    ~Ctx() { desc->shutdown(ctx); }

    ages_view view() { return { buffer, AGES_DIALOG_MAX_CMDS, sizeof(ages_dialog_cmd), 0 }; }
    Cmds taken() const { return Cmds(buffer, buffer + count); }

    ages_result add_asset(uint64_t id, const Bytes& blob)
    {
        const ages_cview v = { blob.data(), blob.size(), 1, 0 };
        return api->asset_register(ctx, id, v);
    }
    ages_dialog_instance create(uint64_t asset, uint64_t seed = 1)
    {
        ages_dialog_instance h = { 0 };
        CHECK(api->instance_create(ctx, asset, 0, seed, &h) == AGES_OK);
        return h;
    }
    ages_dialog_instance_info info(ages_dialog_instance h)
    {
        ages_dialog_instance_info i = {};
        i.size = sizeof(i);
        i.version = AGES_DIALOG_INSTANCE_INFO_VERSION;
        CHECK(api->instance_info(ctx, h, &i) == AGES_OK);
        return i;
    }
    std::vector<ages_dialog_choice> choices(ages_dialog_instance h)
    {
        std::vector<ages_dialog_choice> out(AGES_DIALOG_MAX_CHOICES + 1);
        uint32_t n = 0;
        CHECK(api->choices_read(ctx, h, out.data(), AGES_DIALOG_MAX_CHOICES + 1, &n) == AGES_OK);
        out.resize(n);
        return out;
    }
    Cmds start(ages_dialog_instance h, uint32_t entry)
    {
        const ages_view v = view();
        last = api->start(ctx, h, entry, 0, &v, &count);
        return taken();
    }
    Cmds choose(ages_dialog_instance h, uint32_t index)
    {
        const ages_view v = view();
        last = api->choose(ctx, h, info(h).serial, index, &v, &count);
        return taken();
    }
    Cmds complete(ages_dialog_instance h, int32_t type = AGES_DIALOG_RESULT_DEFAULT, uint32_t node_id = 0)
    {
        const ages_view v = view();
        const ages_dialog_result r = { type, node_id, 0, 0 };
        last = api->complete(ctx, h, info(h).serial, &r, &v, &count);
        return taken();
    }
    Cmds refresh(ages_dialog_instance h)
    {
        const ages_view v = view();
        last = api->refresh(ctx, h, &v, &count);
        return taken();
    }
    void write(ages_dialog_instance h, uint32_t var, int32_t value)
    {
        const ages_dialog_var_write w = { h, var, uint32_t(value) };
        CHECK(api->vars_write(ctx, &w, 1) == AGES_OK);
    }
};

// The node of the LINE command, 0 if there is none.
inline uint32_t line_of(const Cmds& cmds)
{
    for (const ages_dialog_cmd& c : cmds)
        if (c.kind == AGES_DIALOG_CMD_LINE) return c.node_id;
    return 0;
}

// The reason of the ENDED command, 0 (none) if there is none.
inline int32_t ended(const Cmds& cmds)
{
    for (const ages_dialog_cmd& c : cmds)
        if (c.kind == AGES_DIALOG_CMD_ENDED) return c.end_reason;
    return AGES_DIALOG_END_NONE;
}

} // namespace test
