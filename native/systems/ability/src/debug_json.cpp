// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// One actor's whole state as JSON, for the editor.
#include "iface_abilities.hpp"
#include "iface_effects.hpp"
#include "json.hpp"
#include "runtime.hpp"

namespace ages {
namespace ab {

ages_result debug_actor(World& w, Actor& a, const ages_writer* out)
{
    JsonWriter json(w.host);
    json.begin_object();
    json.integer("actor", a.handle);
    json.integer("schema", a.schema->id);
    json.integer("user", a.user);
    json.number("level", a.level);
    json.begin_array("attributes");
    const SchemaLink& s = schema_of(a);
    for (uint32_t c = 0; c < s.count; ++c) {
        json.begin_object();
        json.integer("id", s.attributes[c].id);
        json.number("base", a.base[c]);
        json.number("current", a.current[c]);
        json.end_object();
    }
    json.end_array();
    json.begin_array("tags");
    const tags::Span explicit_tags = a.tags.explicit_tags();
    for (uint32_t i = 0; i < explicit_tags.count; ++i) {
        json.begin_object();
        json.integer("id", explicit_tags.ids[i]);
        json.integer("count", uint64_t(a.tags.explicit_count(explicit_tags.ids[i])));
        json.end_object();
    }
    json.end_array();
    json.begin_array("effects");
    for (const ActiveEffect* e : a.effects) {
        ages_ab_effect_info info;
        effects_info(w, *e, &info);
        json.begin_object();
        json.integer("handle", e->handle);
        json.integer("def", info.def);
        json.integer("stacks", uint64_t(info.stack_count));
        json.number("level", info.level);
        json.number("duration", info.duration);
        json.number("remaining", info.time_remaining);
        json.number("period", info.period);
        json.boolean("inhibited", (info.flags & AGES_AB_EFFECT_INHIBITED) != 0);
        json.boolean("predicted", (info.flags & AGES_AB_EFFECT_PREDICTED) != 0);
        json.end_object();
    }
    json.end_array();
    abl_debug_json(w, a, json);
    json.end_object();
    if (!json.ok()) return AGES_ERR_OUT_OF_MEMORY;
    return out->write(out->user, json.data(), json.size());
}

}  // namespace ab
}  // namespace ages
