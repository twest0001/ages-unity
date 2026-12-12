// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/Tests/GameplayTagCountContainerTests.cpp;
//           Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/Private/Tests/GameplayTagQueryTests.cpp;
//           Engine/Source/Runtime/GameplayTags/Private/Tests/GameplayTagQueryTests.cpp;
//           Engine/Source/Runtime/GameplayTags/Private/Tests/GameplayTagTests.cpp (tag comparison and container tests)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

#include <algorithm>

#include "ages/epic/ages_tags_defs.h"
#include "systems/ability/epic/src/tag_reqs.hpp"
#include "systems/ability/tests/ab_support.hpp"

using namespace abt;
namespace tags = ages::tags;

namespace {

struct Tags {
    Bytes blob;
    tags::Dictionary dictionary;

    explicit Tags(const std::vector<std::string>& names) : blob(tag_dictionary(names))
    {
        CHECK(dictionary.load(blob.data(), blob.size()) == AGES_OK);
    }
};

// A tag container: the explicit tags and their expansion with all parents.
struct Container {
    std::vector<uint32_t> explicit_tags, expanded_tags;

    Container() = default;
    Container(const Tags& t, std::vector<uint32_t> ids) : explicit_tags(std::move(ids))
    {
        std::sort(explicit_tags.begin(), explicit_tags.end());
        explicit_tags.erase(std::unique(explicit_tags.begin(), explicit_tags.end()), explicit_tags.end());
        expanded_tags.resize(64);
        expanded_tags.resize(t.dictionary.expand(span(), expanded_tags.data(), 64));
    }
    tags::Span span() const { return {explicit_tags.data(), uint32_t(explicit_tags.size())}; }
    tags::Span expanded() const { return {expanded_tags.data(), uint32_t(expanded_tags.size())}; }
    bool has_tag(uint32_t id) const { return tags::contains(expanded(), id); }
    bool has_tag_exact(uint32_t id) const { return tags::contains(span(), id); }
    bool has_any(const Container& b) const { return tags::has_any(expanded(), b.span()); }
    bool has_any_exact(const Container& b) const { return tags::has_any_exact(span(), b.span()); }
    bool has_all(const Container& b) const { return tags::has_all(expanded(), b.span()); }
    bool has_all_exact(const Container& b) const { return tags::has_all_exact(span(), b.span()); }
};

void count_container()
{
    const Tags t({"Tests.GenericTag.One", "Tests.GenericTag.Two"});
    const uint32_t parent = tag_id("Tests.GenericTag"), one = tag_id("Tests.GenericTag.One"),
                   two = tag_id("Tests.GenericTag.Two");
    tags::CountContainer counts;
    counts.init(ages::Host(test::host()));
    tags::Vec<tags::CountChange> changes(ages::Host(test::host()), AGES_MEM_TEMP);
    const auto update = [&](uint32_t tag, int32_t delta) {
        CHECK(counts.update(t.dictionary, tag, delta, changes));
    };

    update(one, 1);
    const Container container_one(t, {one}), container_two(t, {two});
    CHECK(tags::has_all(counts.expanded_tags(), container_one.span()));
    CHECK(tags::has_any(counts.expanded_tags(), container_one.span()));
    CHECK(counts.count(one) > 0);
    CHECK(counts.count(one) == 1);
    CHECK(counts.count(parent) == 1);

    CHECK(!tags::has_all(counts.expanded_tags(), container_two.span()));
    CHECK(!tags::has_any(counts.expanded_tags(), container_two.span()));
    CHECK(counts.count(two) == 0);

    update(two, 2);
    CHECK(counts.count(one) == 1);
    CHECK(counts.count(two) == 2);
    CHECK(counts.count(parent) == 3);

    update(one, -1);
    CHECK(!tags::has_all(counts.expanded_tags(), container_one.span()));
    CHECK(!tags::has_any(counts.expanded_tags(), container_one.span()));
    CHECK(counts.count(one) == 0);
    CHECK(counts.count(two) == 2);
    CHECK(counts.count(parent) == 2);

    CHECK(counts.explicit_count(parent) == 0);
    CHECK(counts.explicit_count(one) == 0);
    CHECK(counts.explicit_count(two) == 2);

    CHECK(!tags::contains(counts.explicit_tags(), parent));
    CHECK(!tags::contains(counts.explicit_tags(), one));
    CHECK(tags::contains(counts.explicit_tags(), two));
}

Bytes query(const std::vector<ages_tagq_expr>& exprs, const std::vector<uint32_t>& ids)
{
    Bytes out;
    const ages_writer w = {&out, test::write_bytes};
    CHECK(tags::query_build(exprs.data(), uint32_t(exprs.size()), ids.data(), uint32_t(ids.size()),
                            ages::Host(test::host()), &w)
          == AGES_OK);
    CHECK(tags::query_validate(out.data(), out.size()) == AGES_OK);
    return out;
}

bool matches(const Bytes& q, const Container& c) { return tags::query_eval(q.data(), c.span(), c.expanded()); }

void query_empty_and_non_empty()
{
    const Tags t({"Random.Tag"});
    const Container empty, non_empty(t, {tag_id("Random.Tag")});

    const Bytes nothing = query({}, {});
    CHECK(!matches(nothing, empty));
    CHECK(!matches(nothing, non_empty));

    struct Row {
        int32_t type;
        bool no_tags_empty, no_tags_non_empty, tag_empty, tag_non_empty;
    };
    const Row rows[] = {
        {AGES_TAGQ_ALL_EXPR_MATCH, true, true, true, true},
        {AGES_TAGQ_ALL_TAGS_MATCH, true, true, false, true},
        {AGES_TAGQ_ANY_EXPR_MATCH, false, false, false, false},
        {AGES_TAGQ_ANY_TAGS_MATCH, false, false, false, true},
        {AGES_TAGQ_NO_EXPR_MATCH, true, true, true, true},
        {AGES_TAGQ_NO_TAGS_MATCH, true, true, true, false},
    };
    for (const Row& r : rows) {
        const bool of_tags = r.type == AGES_TAGQ_ALL_TAGS_MATCH || r.type == AGES_TAGQ_ANY_TAGS_MATCH
                             || r.type == AGES_TAGQ_NO_TAGS_MATCH;
        const Bytes without = query({{r.type, 0, 0, 0}}, {});
        CHECK(matches(without, empty) == r.no_tags_empty);
        CHECK(matches(without, non_empty) == r.no_tags_non_empty);
        const Bytes with = query({{r.type, 0, of_tags ? 1u : 0u, 0}},
                                 of_tags ? std::vector<uint32_t>{tag_id("Random.Tag")} : std::vector<uint32_t>{});
        CHECK(matches(with, empty) == r.tag_empty);
        CHECK(matches(with, non_empty) == r.tag_non_empty);
    }
}

// Every require/ignore split of four tags: the requirements and the query built
// from them accept the same containers.
void requirements_match_query()
{
    const Tags t({"Alpha", "Alpha.Beta", "Gamma", "Delta.Epsilon"});
    const uint32_t possible[4] = {tag_id("Alpha"), tag_id("Alpha.Beta"), tag_id("Gamma"), tag_id("Delta.Epsilon")};
    std::vector<Container> containers(1);  // plus the empty one
    for (int index = 0; index < 4; ++index) {
        std::vector<uint32_t> ids = {possible[index]};
        for (int inner = index; inner < 4; ++inner) {
            ids.push_back(possible[inner]);
            containers.emplace_back(t, ids);
        }
    }
    int met = 0;
    for (int scenario = 0; scenario < 81; ++scenario) {
        std::vector<uint32_t> require, ignore;
        for (int tag = 0, rest = scenario; tag < 4; ++tag, rest /= 3) {
            if (rest % 3 == 0) require.push_back(possible[tag]);
            if (rest % 3 == 1) ignore.push_back(possible[tag]);
        }
        std::sort(require.begin(), require.end());
        std::sort(ignore.begin(), ignore.end());

        // ConvertTagFieldsToTagQuery: ALL(all tags of require, no tags of ignore).
        std::vector<ages_tagq_expr> exprs = {{AGES_TAGQ_ALL_EXPR_MATCH, 1, 0, 0}};
        std::vector<uint32_t> ids = require;
        ids.insert(ids.end(), ignore.begin(), ignore.end());
        if (!require.empty()) exprs.push_back({AGES_TAGQ_ALL_TAGS_MATCH, 0, uint32_t(require.size()), 0});
        if (!ignore.empty())
            exprs.push_back({AGES_TAGQ_NO_TAGS_MATCH, uint32_t(require.size()), uint32_t(ignore.size()), 0});
        exprs[0].count = uint32_t(exprs.size() - 1);
        const Bytes q = query(exprs, ids);

        Tail tail(0);
        ages_ab_tag_reqs lists = {}, queried = {};
        lists.require = tail.add(require);
        lists.ignore = tail.add(ignore);
        queried.query = tail.raw(q.data(), q.size(), uint32_t(q.size()));
        ages::ab::Asset asset;
        asset.blob = tail.bytes.data();
        asset.size = tail.bytes.size();

        for (const Container& c : containers) {
            const bool by_lists = ages::ab::reqs_met(asset, lists, c.span(), c.expanded());
            CHECK(by_lists == ages::ab::reqs_met(asset, queried, c.span(), c.expanded()));
            met += by_lists ? 1 : 0;
        }
    }
    CHECK(met > 0 && met < 81 * int(containers.size()));
}

void comparisons_and_containers()
{
    const Tags t({"Effect.Damage.Type1", "Effect.Damage.Type2", "Cue.Burning", "Stack.DiminishingReturns"});
    const uint32_t damage = tag_id("Effect.Damage"), type1 = tag_id("Effect.Damage.Type1"),
                   type2 = tag_id("Effect.Damage.Type2"), cue = tag_id("Cue.Burning"), none = AGES_TAG_NONE;
    CHECK(t.dictionary.contains(tag_id("Stack.DiminishingReturns")));

    const Container single(t, {type1});
    CHECK(type1 != type2 && type1 != damage);
    CHECK(single.has_tag(damage));         // MatchesTag
    CHECK(!single.has_tag_exact(damage));  // MatchesTagExact
    CHECK(!single.has_tag(none) && !single.has_tag_exact(none));
    CHECK(!Container().has_tag(none) && !Container().has_tag_exact(none));
    CHECK(t.dictionary.parent(type1) == damage);

    const Container empty, container(t, {type1, cue}), reverse(t, {cue, type1}), other(t, {type2, cue});
    const Container copy = container;
    CHECK(container.explicit_tags == reverse.explicit_tags);
    CHECK(container.explicit_tags != other.explicit_tags);
    CHECK(container.has_any(other) && container.has_any_exact(other));
    CHECK(!container.has_all(other) && !container.has_all_exact(other));
    CHECK(container.has_all(copy) && container.has_all_exact(copy));
    CHECK(container.has_all(empty) && container.has_all_exact(empty));
    CHECK(!container.has_any(empty) && !container.has_any_exact(empty));
    CHECK(empty.has_all(empty) && empty.has_all_exact(empty));
    CHECK(!empty.has_any(empty) && !empty.has_any_exact(empty));
    CHECK(!empty.has_all(container) && !empty.has_all_exact(container));
    CHECK(!empty.has_any(container) && !empty.has_any_exact(container));
    CHECK(container.has_tag(damage) && !container.has_tag_exact(damage));
    CHECK(!container.has_tag(none) && !container.has_tag_exact(none));

    const Container parent_only(t, {damage});
    CHECK(single.has_any(parent_only));         // MatchesAny
    CHECK(!single.has_any_exact(parent_only));  // MatchesAnyExact
    CHECK(single.has_any(container));
    CHECK(single.has_tag_exact(type1) && single.has_tag(damage) && !single.has_tag_exact(damage));
    const Container parents(t, single.expanded_tags);  // GetGameplayTagParents
    CHECK(parents.has_tag_exact(type1) && parents.has_tag(damage) && parents.has_tag_exact(damage));
}

}  // namespace

int main()
{
    test::section("ABL-A-1 GameplayTagCountContainerTests", count_container);
    test::section("ABL-A-1 GameplayTagQuery empty and non-empty", query_empty_and_non_empty);
    test::section("ABL-A-1 TagRequirements match the converted query", requirements_match_query);
    test::section("ABL-A-1 GameplayTagTests comparison and container", comparisons_and_containers);
    return test::g_failures ? 1 : 0;
}
