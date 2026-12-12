// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Registered query templates: a validated, owned copy of ages_envq_template_desc
// with the run order of every option's tests precomputed. Templates belong to
// the context.
#ifndef AGES_ENVQ_TEMPLATES_HPP
#define AGES_ENVQ_TEMPLATES_HPP

#include "ages/core/core.hpp"
#include "epic/include/ages/epic/ages_envq_defs.h"
#include "ages/ages_envq.h"

namespace ages {
namespace envq {

struct OptionPlan {
    uint32_t root;        // authored generator of the option
    uint32_t leaf_first;  // into Template::leaves: the non-composite generators, in run order
    uint32_t leaf_count;
    uint32_t order_first;  // into order_all / order_single
    uint32_t test_count;
};

struct Template {
    Host host;
    uint64_t id = 0;
    uint64_t hash = 0;
    uint32_t max_items = AGES_ENVQ_DEFAULT_MAX_ITEMS;
    Array<OptionPlan> options;
    Array<ages_envq_generator_desc> gens;
    Array<ages_envq_test_desc> tests;  // tag_query pointers cleared; see blob_offset
    Array<uint32_t> leaves;
    Array<uint32_t> order_all;     // test indices in run order (every mode but single best)
    Array<uint32_t> order_single;  // single best: the most expensive filter runs last
    Array<uint8_t> blobs;
    Array<uint32_t> blob_offset;  // per test
    ages_envq_template_info info{};

    explicit Template(Host h)
        : host(h), options(h), gens(h), tests(h), leaves(h), order_all(h), order_single(h), blobs(h), blob_offset(h)
    {
    }
    const uint8_t* tag_blob(uint32_t test) const { return blobs.data() + blob_offset[test]; }
};

// Validates `desc` (errors are logged through the host) and builds an owned copy.
ages_result template_build(Host host, uint64_t id, const void* desc, Template** out);

}  // namespace envq
}  // namespace ages

#endif
